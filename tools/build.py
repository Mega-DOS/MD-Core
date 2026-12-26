"""tools/build.py  |  Build the guest on the host with Clang and lld-link.

Follow compile_image for the two compiler passes, assembly and final link.
The stack checks assume the exact x64 stubs described in docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

import os
from pathlib import Path
import re
import shutil
from struct import unpack_from
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / ".build"

# Select the guest object format and calling convention explicitly. Even
# on an Arm Mac this compiler invocation emits x86-64 Windows-style COFF.
CLANG = [os.getenv("CLANG", "clang"), "--target=x86_64-pc-windows-msvc"]
STACK = 16384

# Freestanding code cannot rely on a host C library. Keep the compiler
# off vector registers and avoid implicit recovery or stack helpers. The
# checker below needs visible calls, so disable sibling-call optimization.
FLAGS = ["-std=c23", f"-DMD_STACK_BYTES={STACK}", "-ffreestanding", "-mno-red-zone", "-mgeneral-regs-only",
         "-fno-stack-protector", "-fno-asynchronous-unwind-tables", "-fno-unwind-tables",
         "-fno-jump-tables", "-fno-optimize-sibling-calls", "-Wall", "-Wextra", "-Werror"]

# Maximum extra bytes on entry, exclusive of the caller's return address.
# enter switches stacks before using any slots. Hardware pushes up to six
# qwords after aligning the stack. Exception entries use independent ISTs.
ASM = {
    "firmware_locate_protocol": (0, set()),
    "firmware_locate": (0, set()), "firmware_read": (0, set()),
    "firmware_exit": (0, set()), "firmware_map": (0, set()),
    "firmware_protocol": (0, set()), "firmware_variable": (0, set()),
    "user_enter": (64, set()), "raw_enter": (0, set()),
    "enter": (32, {"kernel_entry"}), "load_descriptors": (16, set()),
    "irq_entry": (7 * 8 + 32, {"console_interrupt"}),
    "fault_entry": (15 + 32, {"stop"}), "spurious_entry": (0, set()),
}


def check_switch(path):
    """Check the two straight-line stack changes separately from CALL stubs."""
    # One active caller saves 8 nonvolatiles. Hardware uses a different
    # stack for traps. Check its 5 hardware words + 2 tags + 15 registers.
    lines = [s.partition("//")[0].strip() for s in path.read_text().splitlines()]
    code = [s for s in lines if s and not s.startswith(".")]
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
        "push %rax", "mov $0xfee000b0, %eax", "movl $0, (%rax)", "pop %rax",
        "iretq", "pushq $0", "pushq $80", "jmp .Lcapture",
        "stream_entry:", "pushq $0", "pushq $129", "jmp .Lcapture",
        "exit_entry:", "pushq $0", "pushq $128",
        "testb $3, 24(%rsp)", "jz fault_entry",
        *("push %" + r for r in reversed(user)), "cld", "mov %rsp, %rsi",
        "lea user_cpu(%rip), %rdi", "mov $22, %ecx", "rep movsq",
        *(f"movw %{s}, {2*i}(%rdi)" for i, s in enumerate(("ds", "es", "fs", "gs"))),
        "xor %eax, %eax", "mov %ax, %fs", "mov %ax, %gs", "mov $16, %eax",
        "mov %ax, %ss", "mov %ax, %ds", "mov %ax, %es", "mov parked(%rip), %rsp",
        *("pop %" + r for r in reversed(saved)), "ret",
    ]
    if code != expected or 22 * 8 > STACK:
        raise ValueError("Unchecked ring transition or interrupt stack usage")


def check_handoff(source):
    # Exactly one terminal jump after discarding the monitor stack.
    # Include directives so extra machine bytes cannot hide in a .byte.
    lines = (line.partition("//")[0].strip() for line in source.splitlines())
    if [s for s in lines if s] != [".text", ".globl raw_enter", "raw_enter:",
                                   "cli", "cld", "mov %rdx, %rsp", "jmp *%rcx"]:
        raise ValueError("Unexpected raw handoff")


def check_assembly(sources):
    """Only these straight-line x64 stubs may supply manual frame data."""
    seen = {}
    # Only these UEFI table slots may supply indirect destinations. efi.S
    # tail-jumps through a pointer, so the firmware uses the original return
    # address. We only account for code on our side of that boundary.
    adapters = {"firmware_locate_protocol": "320(%rax)",
                "firmware_protocol": "152(%rax)", "firmware_variable": "72(%rax)",
                "firmware_map": "56(%rax)", "firmware_exit": "232(%rax)",
                "firmware_locate": "184(%rax)", "firmware_read": "24(%rcx)"}
    for path in sources:
        if path.name == "handoff.S":
            check_handoff(path.read_text())
            seen["raw_enter"] = ASM["raw_enter"]
            continue
        if path.name == "switch.S":
            check_switch(path)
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
            elif line.startswith("j") and line == f"jmp *{adapters.pop(name, '')}":
                continue
            elif line == "mov %r8, %rsp" and name == "enter":
                continue
            elif (line.startswith(("mov ", "lea ")) and "%rsp" not in line
                  or line.startswith(("pop %", "lgdt ", "lidt ", "ltr "))
                  or line in ("cli", "cld", "ret", "lretq", "iretq", "ud2", "add $32, %rsp")):
                continue
            else:
                raise ValueError(f"Unaccounted assembly in {path}: {line}")
    if adapters or {k: tuple(v) for k, v in seen.items()} != ASM:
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


def checked_objects(work, sources, flags, optimization, stubs):
    """Compile one restricted output with its own call graph and frame records."""
    early = {n: targets.copy() for n, (_, targets) in stubs.items()}
    final = early.copy()
    frames = {n: size for n, (size, _) in stubs.items()}
    objects = []
    for src in sources:
        obj = work / (src.stem + ".obj")
        if obj in objects:
            raise ValueError(f"Duplicate object {obj}")
        objects.append(obj)
        # Uppercase .S means preprocess the hand-written assembly, then
        # assemble it directly into a relocatable object. No C pass here.
        if src.suffix == ".S":
            subprocess.run(CLANG + ["-c", src, "-o", obj], check=True)
            continue
        # Ask Clang for unoptimized intermediate representation (IR) first.
        # An optimizer could turn a recursive call into a loop before we saw it.
        ir = subprocess.check_output(CLANG + flags + ["-O0", "-S", "-emit-llvm", src, "-o", "-"],
                                     text=True)
        for name, targets in calls(ir, True).items():
            early.setdefault(name, set()).update(targets)
        # Compile a second time for size. -S stops at assembly. The matching
        # .su report records each function's own stack bytes. Assemble this exact
        # .s file so the linker gets the instructions we just checked.
        asm = obj.with_suffix(".s")
        subprocess.run(CLANG + flags + [optimization, "-S", "-fstack-usage", src, "-o", asm], check=True)
        compiled = calls(asm.read_text(), False)
        for line in asm.with_suffix(".su").read_text().splitlines():
            location, size, kind = line.split("\t")
            name = location.split(":")[-1]
            if kind != "static" or name in frames:
                raise ValueError(f"Unverified frame {line}")
            frames[name] = int(size)
        final.update(compiled)
        subprocess.run(CLANG + ["-c", asm, "-o", obj], check=True)

    if frames.keys() != final.keys():
        raise ValueError(f"Missing stack records or functions: {frames.keys() ^ final.keys()}")
    bounds(early, dict.fromkeys(early, 0))
    return objects, final, frames


def check_budget(sizes, entry, extra, budget):
    count, chain = sizes[entry]
    print(f"{count+extra:5d} / {budget:5d} bytes  {chain}")
    if count + extra > budget:
        raise ValueError(f"Stack budget exceeded for {entry}")


def build_driver(work):
    # Link separately. The EFI image carries only immutable bytes, never
    # a privileged call target. Internal relative calls stay in .text.
    # Stage 0 critical user target. Controller access can change media.
    # Enter with four x64 argument slots and an eight-byte return slot.
    # Interrupts switch to a kernel stack, never this private user stack.
    target = work / "driver"
    target.mkdir()
    objects, graph, frames = checked_objects(target, [Path("driver/nvme.c")], FLAGS, "-Oz", {})
    check_budget(bounds(graph, frames), "nvme_main", 40, 4096)
    exe = target / "driver.exe"
    subprocess.run(linker() + ["/entry:nvme_main", "/nodefaultlib", "/fixed",
                   "/base:0x40000000", "/subsystem:native", "/timestamp:0",
                   "/stack:4096,4096", "/out:" + str(exe), *objects], check=True)
    data = exe.read_bytes()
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


def compile_image(work):
    build_driver(work)
    flags = FLAGS + ["-I", work]
    sources = sorted(p for folder in ("boot", "hal", "microkernel", "monitor", "display")
                     for p in Path(folder).glob("*.[cS]"))
    check_assembly([p for p in sources if p.suffix == ".S"])
    objects, final, frames = checked_objects(work, sources, flags, "-Os", ASM)
    # The one-way switch starts a new stack. Reserve for one non-nesting IRQ
    # while the kernel waits. IRQs arriving from ring 3 switch stacks.
    # The loader calls enter, but the first stack allocation in enter is
    # already on the kernel stack. Charge it to that separate root.
    final["efi_main"].remove("enter")
    sizes = bounds(final, frames)
    irq = 15 + 40 + max(sizes["irq_entry"][0], sizes["spurious_entry"][0])
    for entry, extra, budget in (("efi_main", 8, 4096), ("enter", irq, STACK),
                                 ("raw_handoff", 8, STACK),
                                 ("irq_entry", 55, STACK), ("fault_entry", 48, STACK)):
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
    image.replace(BUILD / image.name)
    print("Built .build/monitor.efi")


if __name__ == "__main__":
    os.chdir(ROOT)
    BUILD.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=BUILD) as directory:
        compile_image(Path(directory))
