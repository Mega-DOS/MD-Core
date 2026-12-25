# How the host builds a bootable guest

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

[Context map](../../CONTEXT-MAP.md) · [Build prerequisites](../../README.md#run-the-monitor)

## What connects a C function to an assembly label?

Look at `firmware_exit` in [loader.c](../../boot/loader.c). There's a
declaration and a call, but no C body. Its body lives in
[efi.S](../../boot/efi.S). The linker connects them by name.

Start with `make build` in the [Makefile](../../Makefile). That recipe
runs [build.py](../build.py) on the host. Follow `compile_image`.

| Step | What goes in | What comes out |
| --- | --- | --- |
| Compile | A C source file and its headers | Clang produces assembly instructions for the guest CPU in a temporary `.s` file. |
| Assemble | Generated `.s` or hand-written `.S` | An object file containing machine instructions, names and references that still need addresses. Clang preprocesses uppercase `.S` first. |
| Link | All the guest objects | LLD resolves names such as `firmware_exit` and writes one PE32+ EFI application, `.build/monitor.efi`. |

COFF stands for Common Object File Format. PE32+ is the 64-bit executable
format the firmware loads. Each object is a piece the linker can combine.

The compiler target selects x86-64 instructions, the COFF object format
and the calling convention that UEFI expects. The host can be an Arm Mac.
The guest has no host libraries. The linker selects `efi_main` as the entry
point. The output contains all four guest components.

## See the assembly Clang wrote

After `make build`, run this from the repository root. It uses the build's
compiler settings and leaves a readable listing at `.build/loader.s`.

```sh
python3 -B - <<'PY'
from tools.build import CLANG, FLAGS
from subprocess import run
run(CLANG + FLAGS + ["-Os", "-S", "boot/loader.c", "-o", ".build/loader.s"], check=True)
PY
grep -B 2 -A 2 'callq.*firmware_exit' .build/loader.s
```

Here is the relevant output from Apple Clang 21.0.0.

```text
movq    48(%rsp), %rdx
movq    %rdi, %rcx
callq   firmware_exit
testq   %rax, %rax
je      .LBB0_34
```

Read the first line as “copy eight bytes from the stack into RDX.”
That is the map key. The next line copies the image handle into RCX.
The `q` suffix means a 64-bit operation. After the call, the compiler
tests the status in RAX. A zero result takes the success branch.
Local labels, stack offsets and temporary registers can change on another
build. Compare the two argument registers with the [firmware stub](../../boot/efi.S).

## Why a build can stop before linking

The guest has fixed stacks. A recursive call can grow one without limit.
One pass through Clang records calls before optimization can hide a cycle.
The second generates the instructions we assemble and a `.su` file with
each function's stack use. [build.py](../build.py) also checks the
hand-written assembly against a small set of known stubs.

If A calls B and then C, A's frame stays live for both calls. B and C
take turns. Count A plus the larger child and the return address.
[The build tests](../test_build.py) include a shared child, a cycle and
unresolved destinations. See the [first run](../../boot/README.md#first-serial-run)
for measured inputs, budgets and limits on this check.

## How the file reaches firmware

`make run` starts [q35.py](../q35.py). The [disk builder](../disk.py)
creates a disk with a GUID partition table (GPT) and a FAT32 EFI System
Partition. It writes the boot file at the x64 fallback path. The runner
attaches that disk to an emulated NVMe controller. The guest's firmware
has to find and load the file itself.

Two independent connections reach QEMU. COM1 carries the operator's
bytes. A private socket carries the QEMU Machine Protocol (QMP). For
example, `:break` travels over QMP and the guest's reply comes back on
COM1. The [guest tests](../check_guest.py) use the same separation to
compare a reported memory edit with a direct read of guest RAM.

[The documentation test](../test_docs.py) follows local links and checks
heading fragments as part of `make test`. Run it alone with
`python3 -B tools/test_docs.py` when editing the reading guides.

Next, [trace the first and last firmware calls](../../boot/docs/README.md).
