"""tools/arm_stack.py  |  Bound MD-Core's Arm loader and native stacks.

The two checked stubs allocate nothing. Clang reports static frame sizes
for C, including any saved link register. Firmware internals lie outside
our call graph. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

import re
import subprocess

from ports import ROOT, check_object


SERVICES = {
    "firmware_locate": 184, "firmware_read": 24, "firmware_blt": 16, "firmware_protocol": 152,
    "firmware_locate_protocol": 320, "firmware_variable": 72,
    "firmware_map": 56, "firmware_exit": 232,
}


def check_stub(asm):
    # Keep directives in the comparison. An extra .word could encode an
    # instruction just as easily as a new line of symbolic assembly.
    if asm.stem == "takeover":
        expected = [".text", ".globl enter", "enter:", "msr DAIFSet, #15",
                    "mov sp, x2", "bl kernel_entry", "1:", "wfe", "b 1b"]
    elif asm.stem == "efi":
        expected = [".text"]
        for name, offset in SERVICES.items():
            expected.extend([".globl " + name, name + ":"])
            base = "x0"
            if name not in ("firmware_read", "firmware_blt"):
                base = "x16"
                table = "runtime_services" if name == "firmware_variable" else "boot_services"
                expected.extend([f"adrp x16, {table}", f"ldr x16, [x16, :lo12:{table}]"])
            expected.extend([f"ldr x16, [{base}, #{offset}]", "br x16"])
    else:
        raise ValueError(f"Unknown Arm stub {asm}")
    if [s.strip() for s in asm.read_text().splitlines() if s.strip()] != expected:
        raise ValueError(f"Unverified Arm stub {asm}")


def early_calls(ir, graph):
    # An indirect call or cycle can disappear during optimization. Inspect
    # the original calls too, including assembly that bypasses Clang's
    # frame accounting. Allow only the checked instructions in cpu.h.
    for line in ir.splitlines():
        if entry := re.match(r"define .*?@(\w+)\(", line):
            current = graph.setdefault(entry[1], set())
        if line.startswith("module asm") or re.search(r"\b(callbr|indirectbr|invoke)\s", line):
            raise ValueError(f"Unchecked Arm transfer: {line}")
        if not re.search(r"\bcall\s", line):
            continue
        if re.search(r'call (void asm sideeffect "wfe", "~\{memory\}"|'
                     r'i64 asm sideeffect "(mov \$0, sp|mrs \$0, CurrentEL)", "=r")\(\)', line):
            continue
        # A stage-one translation probe uses one register input/output,
        # synchronizes PAR_EL1 and never touches the stack or transfers control.
        if re.search(r'call i64 asm sideeffect "at s1e[12][rw], \$1\\0Aisb\\0Amrs \$0, par_el1", '
                     r'"=r,r,~\{memory\}"\(i64 %\w+\)', line):
            continue
        # A symbol in a quoted assembly string is never a direct call.
        target = re.search(r'\bcall [^(@"%]*@([\w.]+)\(', line)
        if not target:
            raise ValueError(f"Unresolved Arm call: {line}")
        if not target[1].startswith("llvm."):
            current.add(target[1])


def compiled_calls(code):
    # Clang can introduce helper calls even for intrinsic operations.
    # Read every BL in the actual assembler input. Only intra-function
    # branches to compiler-local labels may bypass the call graph.
    graph = {}
    current = None
    for line in code.splitlines():
        if entry := re.match(r"^(\w+):\s+// @\1$", line):
            current = graph[entry[1]] = set()
        instruction = line.partition("//")[0].strip()
        if instruction.endswith(":"):
            continue
        if call := re.fullmatch(r"bl\s+(\w+)", instruction):
            if current is None:
                raise ValueError(f"Arm call outside a function: {line}")
            current.add(call[1])
        elif re.match(r"(?:b(?:\.\w+)?|[ct]bn?z)\s", instruction):
            if not re.search(r"\s\.LBB\d+_\d+$", instruction):
                raise ValueError(f"Unexpected Arm tail transfer: {line}")
        elif instruction != "ret" and re.match(r"(?:bl|br(?!k)|ret|eret)", instruction):
            raise ValueError(f"Unresolved Arm transfer: {line}")
    return graph


def bounds(graph, frames):
    # BL stores the return address in X30. Callees run one at a time,
    # while the caller's frame stays live throughout the deepest call.
    sizes = {}
    # A firmware dispatch is a known boundary only on the loader stack.
    # Follow every path, including shorter paths omitted from the report.
    firmware = {name: name for name in SERVICES}
    pending = set(graph)
    while pending:
        ready = {name for name in pending if graph[name] <= sizes.keys()}
        if not ready:
            raise ValueError(f"Cycle or unresolved Arm call: {[(n, graph[n]-sizes.keys()) for n in pending]}")
        for name in ready:
            for target in graph[name]:
                if target in firmware:
                    firmware[name] = firmware[target]
            count, path = max((sizes[target] for target in graph[name]), default=(0, ""))
            sizes[name] = frames[name] + count, name + (" -> " + path if path else "")
        pending -= ready
    if "enter" in firmware:
        raise ValueError(f"Native Arm stack reaches {firmware['enter']} after firmware exit")
    return sizes


def arm_objects(port, work, sources, flags):
    compiler = port.cpu.compiler()
    objects = []
    graph = {name: set() for name in SERVICES}
    graph["enter"] = {"kernel_entry"}
    early = {name: targets.copy() for name, targets in graph.items()}
    frames = dict.fromkeys(graph, 0)
    stubs = set()
    for source in sources:
        obj = work / (source.stem + ".obj")
        if obj in objects or source.suffix not in (".S", ".c"):
            raise ValueError(f"Unexpected or duplicate Arm source {source}")
        asm = obj.with_suffix(".s")
        if source.suffix == ".S":
            subprocess.run(compiler + port.includes() + ["-E", "-P", ROOT / source, "-o", asm], check=True)
            check_stub(asm)
            stubs.add(asm.stem)
        else:
            # Disable IR optimization passes while keeping the same
            # preprocessor choices (notably __OPTIMIZE__) as the .s pass.
            compile_c = compiler + flags + ["-Os", "-S", ROOT / source]
            ir = subprocess.check_output(compile_c + ["-Xclang", "-disable-llvm-passes",
                                                      "-emit-llvm", "-o", "-"], text=True)
            early_calls(ir, early)
            subprocess.run(compile_c + ["-fstack-usage", "-o", asm], check=True)
            graph.update(compiled_calls(asm.read_text()))
            for line in asm.with_suffix(".su").read_text().splitlines():
                location, size, kind = line.split("\t")
                name = location.split(":")[-1]
                if kind != "static" or name in frames:
                    raise ValueError(f"Unverified Arm frame {line}")
                frames[name] = int(size)
        subprocess.run(compiler + ["-c", asm, "-o", obj], check=True)
        check_object(source, port.cpu, obj)
        objects.append(obj)
    if stubs != {"efi", "takeover"}:
        raise ValueError("Missing Arm stubs")
    if graph.keys() != frames.keys():
        raise ValueError(f"Arm frame mismatch: {graph.keys() ^ frames.keys()}")
    bounds(early, dict.fromkeys(early, 0))
    # Enter switches SP before making its first call. Charge that call
    # and all its descendants to the new stack alone.
    if "enter" not in graph.get("efi_main", set()):
        raise ValueError("Missing Arm stack switch in efi_main")
    graph["efi_main"].remove("enter")
    sizes = bounds(graph, frames)
    for entry, budget in (("efi_main", 4096), ("enter", port.cpu.stack)):
        count, path = sizes[entry]
        print(f"{count:5d} / {budget:5d} bytes  {path}")
        if count > budget:
            raise ValueError(f"Stack budget exceeded for {entry}")
    return objects
