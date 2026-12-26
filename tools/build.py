"""tools/build.py  |  Build the guest on the host with Clang and lld-link.

Follow compile_image for the two compiler passes, assembly and final link.
The port selects sources and compiler settings. The x64 stack checks
assume the exact preprocessed stubs described in docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

import os
from pathlib import Path
import re
import shutil
from struct import unpack_from
import subprocess
import tempfile

from driver_objects import check_driver, support
from ports import BUILD, ROOT, check_object, check_pe, publish, selected

# Maximum extra bytes on entry, exclusive of the caller's return address.
# enter switches stacks before using any slots. Hardware pushes up to six
# qwords after aligning the stack. Exception entries use independent ISTs.
ASM = {
    "firmware_locate_protocol": (0, set()), "firmware_blt": (0, set()),
    "firmware_locate": (0, set()), "firmware_read": (0, set()),
    "firmware_exit": (0, set()), "firmware_map": (0, set()),
    "firmware_protocol": (0, set()), "firmware_variable": (0, set()),
    "user_enter": (64, set()), "raw_enter": (0, set()),
    "enter": (32, {"kernel_entry"}), "load_descriptors": (16, set()),
    "irq_entry": (7 * 8 + 32, {"console_interrupt"}),
    "fault_entry": (15 + 32, {"stop"}), "spurious_entry": (0, set()),
}


IRQ_HARDWARE = 15 + 5 * 8  # alignment, SS, RSP, RFLAGS, CS, RIP
TICK_SAVE = 8  # check_switch verifies the single RAX push


def check_switch(path, stack, *, kernel_stack=None):
    """Check the two straight-line stack changes separately from CALL stubs."""
    # One active caller saves 8 nonvolatiles. A user trap uses the kernel
    # stack for 5 hardware words + 2 tags + 15 registers (176 bytes). The
    # stale kernel tick stays on the interrupted kernel stack: 5 hardware
    # words, saved RAX, and up to 15 bytes of alignment slack (63 bytes).
    lines = [s.partition("//")[0].strip() for s in path.read_text().splitlines()]
    code = [s for s in lines if s and (not s.startswith(".") or s.endswith(":"))]
    saved = "rbx rbp rsi rdi r12 r13 r14 r15".split()
    user = "rax rbx rcx rdx rbp rsi rdi r8 r9 r10 r11 r12 r13 r14 r15".split()
    traps = []
    for vector in (0, 1, 3, 4, 5, 6, 7, 10, 11, 12, 13, 14, 16, 17, 19):
        traps.append(f"trap{vector}:")
        if vector not in (10, 11, 12, 13, 14, 17):
            traps.append("pushq $0")
        traps.extend([f"pushq ${vector}", "jmp .Lcapture"])
    expected = [
        "parked:", "user_enter:", *("push %" + r for r in saved),
        "mov %rsp, parked(%rip)",
        *(f"movw user_cpu+{176+2*i}(%rip), %{s}" for i, s in enumerate(("ds", "es", "fs", "gs"))),
        "lea user_cpu(%rip), %rsp",
        *("pop %" + r for r in user), "add $16, %rsp", "iretq",
        *traps, "timer_entry:", "testb $3, 8(%rsp)", "jnz .Luser_tick",
        "push %rax", "mov apic_eoi(%rip), %rax", "movl $0, (%rax)", "pop %rax",
        "iretq", ".Luser_tick:", "pushq $0", "pushq $80", "jmp .Lcapture",
        "stream_entry:", "pushq $0", "pushq $129", "jmp .Lcapture",
        "exit_entry:", "pushq $0", "pushq $128",
        ".Lcapture:", "testb $3, 24(%rsp)", "jz fault_entry",
        *("push %" + r for r in reversed(user)), "cld", "mov %rsp, %rsi",
        "lea user_cpu(%rip), %rdi", "mov $22, %ecx", "rep movsq",
        *(f"movw %{s}, {2*i}(%rdi)" for i, s in enumerate(("ds", "es", "fs", "gs"))),
        "xor %eax, %eax", "mov %ax, %fs", "mov %ax, %gs", "mov $16, %eax",
        "mov %ax, %ss", "mov %ax, %ds", "mov %ax, %es", "mov parked(%rip), %rsp",
        *("pop %" + r for r in reversed(saved)), "ret",
    ]
    if kernel_stack is None:
        kernel_stack = stack
    if code != expected or 22 * 8 > stack or IRQ_HARDWARE + TICK_SAVE > kernel_stack:
        raise ValueError("Unchecked ring transition or interrupt stack usage")


def check_takeover(source):
    # The x64 third argument is the fresh stack. The only outgoing call
    # requires four home slots and has no legitimate return path.
    code = [line.partition("//")[0].strip() for line in source.splitlines()]
    if [s for s in code if s] != [".text", ".globl enter", "enter:", "cli", "cld",
                                 "mov %r8, %rsp", "sub $32, %rsp", "call kernel_entry", "ud2"]:
        raise ValueError("Unexpected x64 stack entry")


def check_handoff(source):
    # Exactly one terminal jump after discarding the monitor stack.
    # Include directives so extra machine bytes cannot hide in a .byte.
    lines = (line.partition("//")[0].strip() for line in source.splitlines())
    if [s for s in lines if s] != [".text", ".globl raw_enter", "raw_enter:",
                                   "cli", "cld", "mov %rdx, %rsp", "jmp *%rcx"]:
        raise ValueError("Unexpected raw handoff")


def check_assembly(sources, stack):
    """Only these straight-line x64 stubs may supply manual frame data."""
    seen = {}
    # Each UEFI adapter must preserve the firmware caller's exact stack.
    # No stack instructions, additional calls or alternate table slots.
    adapters = {"firmware_locate": "184(%rax)", "firmware_read": "24(%rcx)",
                "firmware_blt": "16(%rcx)",
                "firmware_protocol": "152(%rax)", "firmware_locate_protocol": "320(%rax)",
                "firmware_variable": "72(%rax)", "firmware_map": "56(%rax)",
                "firmware_exit": "232(%rax)"}
    for path in sources:
        if path.stem == "efi":
            expected = [".text"]
            for name, operand in adapters.items():
                expected.extend([".globl " + name, name + ":"])
                if name not in ("firmware_read", "firmware_blt"):
                    table = "runtime_services" if name == "firmware_variable" else "boot_services"
                    expected.append(f"mov {table}(%rip), %rax")
                expected.append(f"jmp *{operand}")
                seen[name] = ASM[name]
            if [s.strip() for s in path.read_text().splitlines() if s.strip()] != expected:
                raise ValueError("Unexpected UEFI adapter or stack adjustment")
            continue
        if path.stem == "takeover":
            check_takeover(path.read_text())
            seen["enter"] = ASM["enter"]
            continue
        if path.stem == "handoff":
            check_handoff(path.read_text())
            seen["raw_enter"] = ASM["raw_enter"]
            continue
        if path.stem == "switch":
            check_switch(path, stack)
            seen["user_enter"] = ASM["user_enter"]
            continue
        for line in path.read_text().splitlines():
            line = line.partition("//")[0].strip()
            if not line or line.startswith("."):
                continue
            if line.endswith(":"):
                name = line[:-1]
                seen[name] = [0, set()]
                continue
            if line.startswith("push"):
                seen[name][0] += 8
            elif line.startswith("call "):
                seen[name][1].add(line.split()[1])
            elif line.startswith("sub $") and line.endswith(", %rsp"):
                seen[name][0] += int(line.split("$")[1].split(",")[0])
            elif line == "and $-16, %rsp":
                seen[name][0] += 15
            elif (line.startswith(("mov ", "lea ")) and "%rsp" not in line
                  or line.startswith(("pop %", "lgdt ", "lidt ", "ltr "))
                  or line in ("cli", "cld", "ret", "lretq", "iretq", "ud2", "add $32, %rsp")):
                continue
            else:
                raise ValueError(f"Unaccounted assembly in {path}: {line}")
    if {k: tuple(v) for k, v in seen.items()} != ASM:
        raise ValueError(f"Assembly contract changed: {seen}")


def calls(code, ir):
    """Read direct edges before inlining and from the assembler's actual input."""
    edges = {}
    in_text = True
    for line in code.splitlines():
        # Clang annotates both functions and read-only objects with
        # "# @name". Only labels in the code section can start a frame.
        # Keep checking every call and matching against the .su records.
        if not ir and line.strip().startswith((".text", ".data", ".bss", ".section")):
            in_text = line.strip().startswith(".text")
        entry = re.match(r"define .*?@(\w+)\(" if ir else r"^(\w+):\s+#", line)
        if entry and in_text:
            name = entry[1]
            edges[name] = set()
        if ir:
            if not re.search(r"\bcall\b", line) or " asm " in line:
                continue
            target = re.search(r"\bcall [^(@]*@([\w.]+)\(", line)
            if target and target[1].startswith("llvm."):
                continue
        else:
            if re.match(r"\s+j\w+\s+(?!\.L)\S", line):
                raise ValueError(f"Unexpected tail transfer: {line}")
            if not re.match(r"\s+call", line):
                continue
            target = re.match(r"\s+callq?\s+(\w+)\s*(?:#.*)?$", line)
        if not target:
            raise ValueError(f"Unresolved call: {line}")
        edges[name].add(target[1])
    return edges


def bounds(graph, frames):
    # Start at leaves whose callees are all accounted for. A caller keeps
    # its own frame throughout a call, but its sibling calls do not overlap.
    # Each x64 CALL pushes an extra eight-byte return address.
    pending = set(graph)
    done = {}
    while pending:
        ready = {name for name in pending if graph[name] <= done.keys()}
        if not ready:
            raise ValueError(f"Cycle or unresolved call: {[(n, graph[n]-done.keys()) for n in pending]}")
        for name in sorted(ready):
            size, path = max(((8 + done[n][0], " -> " + done[n][1]) for n in graph[name]),
                             default=(0, ""))
            done[name] = size + frames[name], name + path
        pending -= ready
    return done


def linker():
    zig = BUILD / "tools/ziglang/zig"
    path = os.getenv("LLD_LINK") or shutil.which("lld-link")
    return [path] if path else [zig if zig.exists() else "zig", "lld-link"]


def prepare_assembly(port, work, sources):
    # Bind the board constants first. Check the exact assembly we will
    # hand to the assembler, including macros expanded for this pairing.
    if port.cpu.arch != "x86_64":
        raise ValueError("No assembly and stack proof for this CPU")
    checked = []
    for src in sources:
        if src.suffix == ".S":
            asm = work / (src.stem + ".s")
            subprocess.run(port.cpu.compiler() + port.includes()
                           + ["-E", "-P", ROOT / src, "-o", asm], check=True)
            checked.append(asm)
        else:
            checked.append(src)
    check_assembly([p for p in checked if p.suffix == ".s"], port.cpu.stack)
    return checked


def checked_objects(cpu, work, sources, flags, optimization, stubs):
    """Compile one restricted output with its own call graph and frame records."""
    compiler = cpu.compiler()
    early = {n: targets.copy() for n, (_, targets) in stubs.items()}
    final = early.copy()
    frames = {n: size for n, (size, _) in stubs.items()}
    objects = []
    for src in sources:
        obj = work / (src.stem + ".obj")
        if obj in objects:
            raise ValueError(f"Duplicate object {obj}")
        objects.append(obj)
        if src.suffix == ".s":
            subprocess.run(compiler + ["-c", src, "-o", obj], check=True)
            check_object(src, cpu, obj)
            continue
        # Ask Clang for unoptimized intermediate representation (IR) first.
        # An optimizer could turn a recursive call into a loop before we saw it.
        ir = subprocess.check_output(compiler + flags + ["-O0", "-S", "-emit-llvm", src, "-o", "-"],
                                     text=True)
        for name, targets in calls(ir, True).items():
            early.setdefault(name, set()).update(targets)
        # Compile a second time for size. -S stops at assembly. The matching
        # .su report records each function's own stack bytes. Assemble this exact
        # .s file so the linker gets the instructions we just checked.
        asm = obj.with_suffix(".s")
        subprocess.run(compiler + flags + [optimization, "-S", "-fstack-usage", src, "-o", asm], check=True)
        compiled = calls(asm.read_text(), False)
        for line in asm.with_suffix(".su").read_text().splitlines():
            location, size, kind = line.split("\t")
            name = location.split(":")[-1]
            if kind != "static" or name in frames:
                raise ValueError(f"Unverified frame {line}")
            frames[name] = int(size)
        final.update(compiled)
        subprocess.run(compiler + ["-c", asm, "-o", obj], check=True)
        check_object(src, cpu, obj)

    if frames.keys() != final.keys():
        raise ValueError(f"Missing stack records or functions: {frames.keys() ^ final.keys()}")
    bounds(early, dict.fromkeys(early, 0))
    return objects, final, frames


def check_budget(sizes, entry, extra, budget):
    count, chain = sizes[entry]
    print(f"{count+extra:5d} / {budget:5d} bytes  {chain}")
    if count + extra > budget:
        raise ValueError(f"Stack budget exceeded for {entry}")


def build_driver(port, work):
    # Link separately. The EFI image carries only immutable bytes, never
    # a privileged call target. Internal relative calls stay in .text.
    # Stage 0 critical user target. Controller access can change media.
    # Enter with four x64 argument slots and an eight-byte return slot.
    # Interrupts switch to a kernel stack, never this private user stack.
    target = work / "driver"
    target.mkdir()
    objects, graph, frames = checked_objects(
        port.cpu, target, [Path("driver/nvme.c"), support(port.cpu.arch)], port.cpu.flags(), "-Oz", {})
    check_driver(port.cpu, *objects)
    check_budget(bounds(graph, frames), "nvme_main", 40, 4096)
    exe = target / "driver.exe"
    subprocess.run(linker() + ["/entry:nvme_main", "/nodefaultlib", "/fixed",
                   "/base:0x40000000", "/subsystem:native", "/timestamp:0",
                   "/stack:4096,4096", "/out:" + str(exe), *objects], check=True)
    data = exe.read_bytes()
    check_pe(data, port.cpu, "driver")
    pe, = unpack_from("<I", data, 60)
    opt = pe + 24
    entry, = unpack_from("<I", data, opt + 16)
    section = opt + 240
    size, rva, raw, offset = unpack_from("<IIII", data, section + 8)
    if (unpack_from("<H", data, pe + 6)[0] != 1 or data[section:section+8] != b".text\0\0\0"
            or rva != 4096 or not 0 < size <= min(raw, 4096) or offset + raw > len(data)
            or not rva <= entry < rva + size or any(data[opt+112:section])):
        raise ValueError("Driver must be one private static RX page")
    code = ",".join(map(str, data[offset:offset+size]))
    (work / "driver_image.h").write_text(
        f"enum {{ DRIVER_ENTRY = {entry-rva} }};\nstatic const uint8_t driver_code[] = {{{code}}};\n")


def arm_checkpoint(port, work, invalid):
    from arm_stack import arm_objects
    flags = port.cpu.flags() + port.includes()
    if invalid:
        flags.append("-DTEST_INVALID_HANDOFF")
    objects = arm_objects(port, work, port.sources(), flags)
    image = work / ("invalid.efi" if invalid else "checkpoint.efi")
    subprocess.run(linker() + ["/machine:arm64", "/subsystem:efi_application",
                   "/entry:efi_main", "/nodefaultlib", "/base:0x41000000",
                   "/timestamp:0", "/out:" + str(image), *objects], check=True)
    publish(port, image)


def compile_image(port, work):
    sources = prepare_assembly(port, work, port.sources())
    build_driver(port, work)
    flags = port.cpu.flags() + port.includes() + ["-I", work]
    objects, final, frames = checked_objects(port.cpu, work, sources, flags, "-Os", ASM)
    stack = port.cpu.stack
    # The one-way switch starts a new stack. Reserve for one non-nesting IRQ
    # while the kernel waits. IRQs arriving from ring 3 switch stacks.
    # The loader calls enter, but the first stack allocation in enter is
    # already on the kernel stack. Charge it to that separate root.
    final["efi_main"].remove("enter")
    sizes = bounds(final, frames)
    irq = IRQ_HARDWARE + max(sizes["irq_entry"][0], sizes["spurious_entry"][0], TICK_SAVE)
    for entry, extra, budget in (("efi_main", 8, 4096), ("enter", irq, stack),
                                 ("raw_handoff", 8, stack),
                                 ("irq_entry", IRQ_HARDWARE, stack), ("fault_entry", 48, stack)):
        check_budget(sizes, entry, extra, budget)

    command = linker()
    # The linker resolves references between our objects and writes a PE32+
    # image. Choose the EFI subsystem and our own entry instead of CRT startup.
    # Suppress the link timestamp so identical inputs can compare byte for byte.
    image = work / "monitor.efi"
    subprocess.run(command + ["/subsystem:efi_application", "/entry:efi_main", "/nodefaultlib",
                              "/base:0x100000", "/timestamp:0", "/out:" + str(image), *objects],
                   check=True)
    # Only publish after a successful link. The temporary directory lives
    # under .build so a failed attempt leaves the previous EFI file intact.
    publish(port, image)


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--negative", action="store_true", help="also build the invalid Arm handoff")
    args = parser.parse_args()
    port = selected()
    if args.negative and port.platform != "virt":
        parser.error("invalid handoff requires aarch64/virt")
    os.chdir(ROOT)
    port.output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=port.output) as directory:
        if port.platform == "virt":
            arm_checkpoint(port, Path(directory), False)
        else:
            compile_image(port, Path(directory))
    if args.negative:
        with tempfile.TemporaryDirectory(dir=port.output) as directory:
            arm_checkpoint(port, Path(directory), True)
