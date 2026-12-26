# How the host builds a bootable guest

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

[Context map](../../CONTEXT-MAP.md) · [Build prerequisites](../../README.md#run-the-monitor)

## Check both UEFI guests

Run `make regression` from the checkout root. The runner builds the
x86-64 monitor once. It boots a fresh copy of the same disk with each
pair, both serial-only and with standard VGA. It repeats the full Q35
suite for each pair, then runs the [Arm checkpoint](#boot-the-arm-checkpoint).
Use `make regression REGRESSION_ARGS=--arm-first` for the opposite CPU
order. The two CPUs have [separate build outputs](#select-the-cpu-and-board).
Save the first reports before repeating the run.

### Prepare the host

Use the [monitor prerequisites](../../README.md#run-the-monitor) with
Clang and LLD supporting **both** Windows COFF targets. Both emulators
need TCG, NVMe and their machine's IOMMU. The measured run used Python
3.9.6, Apple Clang 21.0.0, Zig 0.14.1's LLD and both QEMU 10.0.12
engines from UTM 5.0.9.

1. Put `qemu-system-x86_64` and `qemu-system-aarch64` on PATH or install
   UTM 5 in Applications on macOS. The [selector](../engine.py) tries
   each executable separately. If absent, it builds the [UTM CLI
   adapter](../utm.c) for that CPU and uses the bundle's ROM directory.
   Standalone engines use their own defaults. `QEMU` selects x86-64
   and `QEMU_AARCH64` selects Arm. Explicit flags override those variables.
   A missing requested executable or resource directory fails that guest.
2. Prepare the [pinned OVMF pair and check the hashes](https://github.com/Mega-DOS/MD-Design/blob/5451a303d4868f66b2612000a5c56ba2c9e86317/research/small-uefi.md#repeat-the-experiment).
   Place `edk2-x86_64-code.fd` and `edk2-i386-vars.fd` in `.build/firmware/`
   or supply their paths. For an independent serial boot with UTM's
   pair, set `fw=/Applications/UTM.app/Contents/Resources/qemu` and run
   `make run Q35_ARGS="--code $fw/edk2-x86_64-code.fd --vars $fw/edk2-i386-vars.fd"`.
   [Q35 discovery](../../hal/docs/README.md#where-the-pcie-window-came-from)
   checks the PCIe window at startup for either pair.
3. Supply UTM 5.0.9's x86 code and variables as well. The defaults
   use the same two filenames under `/Applications/UTM.app/Contents/Resources/qemu`.
   On any host, supply both paths together with `--utm-code` and `--utm-vars`
   to use local copies. The [fixture manifest](../ovmf.json) identifies
   both code/template combinations by SHA-256. A partial, duplicate,
   changed or mixed pair fails before the PC boots. The reference variables
   are raw and UTM's use qcow2. Both code images are raw. These identities
   belong to the regression. The guest discovers its resources at boot.
4. Supply the [ArmVirt pair](#boot-the-arm-checkpoint) or leave both
   local Arm files absent to use UTM's installed templates. Each guest
   gets a private variables copy and fresh GPT disk with a temporary
   overlay. The runner refuses variable containers that depend on an
   external file. No firmware download, display, network or physical
   disk is involved.

For example, with paths set in your shell, the same command accepts
all inputs separately. Omit either resources flag if unneeded.

```sh
python3 -Bu tools/regression.py \
  --q35-qemu "$pc_qemu" --q35-resources "$pc_roms" \
  --q35-code "$ovmf" --q35-vars "$pc_vars" \
  --utm-code "$utm_x86_code" --utm-vars "$utm_i386_vars" \
  --virt-qemu "$arm_qemu" --virt-resources "$arm_roms" \
  --virt-code "$armvirt" --virt-vars "$arm_vars"
```

### Read the results

The [combined runner](../regression.py) starts with `make test-host`.
That includes the [two-CPU object checks](#check-guest-portability),
synthetic Process and monitor targets, memory fixtures, ownership checks
and stack tests. Each real build also checks its own assembly, stack and
linked image. Then look under `.build/regression/`.

| Report | What a pass establishes |
| --- | --- |
| `q35.json` | Reference OVMF, raw variables. COM1 and PS/2 worked on Q35 with the 1280 × 800 display. The serial-only boot also answered commands. |
| `q35-utm.json` | UTM OVMF, qcow2 variables. The same checks passed with 800 × 600 and serial-only. EFI and disk SHA-256 values match the reference run. |
| `virt.json` | Two fresh boots reported [native entry and a balanced memory ledger](../../boot/docs/README.md#armvirt-serial-checkpoint) on PL011. The invalid handoff produced only the refusal marker. Arm stops there. User execution, interrupts, independent NVMe reads, SMMU isolation and an interactive monitor remain open. |

Both PC reports require the full `make test` guest suite, including
protected execution, BREAK and CONT, DMA denial and revocation, driver
recovery, [sector comparisons](#how-to-check-native-reads) and replaced
disk refusal. Inspect `boots.serial` and `boots.vga` for actual command
replies, the ledger, ECAM and NVMe ranges. The VGA entry includes GOP
geometry, the framebuffer range and a keyboard reply. The runner checks
the original firmware files again after each suite, including on failure.

Each JSON report includes the target, CPU, memory, compiler, command
arguments, emulator version, firmware and image hashes, checked serial
output and outcome when available. Replay the command arrays from the
root with `ARCH` and `PLATFORM` set to the report's `arch` and `board`.
The matching logs and `host.log` keep command output and diagnostics.
Each Q35 launch logs its mode and actual QEMU arguments. The monitor,
screen and keyboard checks must finish before a runner can publish
both prompts. The last launch helps identify a failed or timed-out boot.
Individual screenshot files in `.build/` show the most recent run.

The first failing step stops the run. A pending report means the target
has no result from this attempt. A successful host check or a marker
printed to host stdout cannot pass a guest. The default deadline is
600 seconds per command (`--timeout`) and 30 seconds per Arm boot
(`--virt-timeout`). On timeout the host stops the runner and its guest.
The [failure tests](../test_regression.py) use disposable files and
short deadlines. Use `make test` for Q35 alone or `make arm` for Arm.
Neither guest provides physical-machine evidence.

## Check the ownership map

Run `python3 -B tools/test_docs.py` from the checkout. This part of
`make test` works offline, before the first build and without a guest.

A source component is a top-level folder containing C, headers, assembly,
Objective-C or Python (`.c`, `.h`, `.s`, `.S`, `.m` or `.py`) at any depth.
The walk skips hidden directories, including `.build` with its images and
local toolchain. Documentation alone does not create a component.

Add a local file link under [Where code belongs](../../CONTEXT-MAP.md#where-code-belongs)
for each such component. A component can serve several responsibilities.
A link in the reading order or troubleshooting table alone leaves the owner
unclear. The ordinary link check also verifies the destination and any
heading fragment.

## Select the CPU and board

`make build` selects `ARCH=x86_64 PLATFORM=q35`. To name them explicitly
and exercise protected execution, use `make ARCH=x86_64 PLATFORM=q35 native`.
Use `make dma` for the live VT-d checks. The same selectors reach
`make programs`, the EFI builder and the runner. The latter two can also
read the exported environment directly.

[Port selection](../ports.py) checks the pair before the first output
or firmware access. `make ARCH=aarch64 PLATFORM=virt run` builds the
[Arm checkpoint](#boot-the-arm-checkpoint) and boots it twice. Both
crossed pairs and unknown names fail. Only Q35 supports programs and
the interactive monitor. Follow the Q35 build below.

1. Combine common sources, UEFI adaptation, CPU files and board files.
   Board and CPU include directories provide distinct private contracts.
   The x64 Windows triple selects the native calling convention for
   C and assembly. Device discovery still runs inside the selected board.
2. [Preprocess](../build.py) each selected assembly file into the private
   build directory. Check the actual instructions, including board
   constants, then assemble those same files. The loader abandons its
   firmware stack at [enter](../../hal/x86_64/takeover.S). The call graph
   charges its home slots to the bootstrap stack. Check each object and
   linked image against the selected machine.
3. Build objects and the embedded driver header in a new temporary
   directory per invocation. Publish successful images under
   `.build/x86_64-q35/`. Relative links keep `.build/monitor.efi` and
   the existing program paths usable on Q35. The [runner](../q35.py)
   checks the selected EFI file before building a fresh disk in memory.
   Each guest has its own private disk snapshot and variable store.

Run `python3 -B tools/test_ports.py` for the [selection checks](../test_ports.py).
They include an old image beside an unsupported request, an omitted EFI
adapter, a wrong stack register and an image of the wrong CPU type.

## Boot the Arm checkpoint

Use `make arm` for two fresh boots and a rejected handoff. The
[runner](../virt.py) uses `qemu-system-aarch64` on PATH or builds the
UTM engine adapter. It looks for `edk2-aarch64-code.fd` and
`edk2-aarch64-vars.fd` in `.build/firmware`. If both are absent, UTM's
installed template pair is eligible. Each boot uses its own variables
copy and NVMe overlay. Nothing is downloaded. For explicit inputs use

```sh
make arm VIRT_ARGS="--qemu /path/qemu-system-aarch64 --resources /path/qemu --code /path/code.fd --vars /path/vars.fd --timeout 30"
```

Run `make test-virt` for the [synthetic trees](../../hal/tests/test_tree.c),
[loader and UART failures](../../hal/tests/test_virt.c). Run `make test-memory`
to check how reservations affect the page ledger. For each good boot
the [runner](../virt.py) asks QEMU for `info mtree -f` on a private QMP
socket. Only the CPU's effective view counts. The RAM and PL011 bases
and sizes must match the native serial output. The combined report
stores both views in `machine_maps` for inspection.

The [build](../build.py) selects `aarch64-pc-windows-msvc`, C23,
freestanding general registers, no red zone, stack protector, jump tables,
unwind tables or sibling calls. See [CPU flags](../ports.py). Apple Clang
21.0.0 (clang-2100.5.3.3) used `-Os`. LLD links `/machine:arm64` at
`0x41000000` with `/entry:efi_main` and the EFI application subsystem.
Each image in `.build/aarch64-virt` must have a valid aligned entry
in initialized executable bytes. The disk builder places that image
at the target's own FAT fallback path.

[Arm stack checking](../arm_stack.py) compares the preprocessed stubs
to their exact contracts and checks direct calls in IR before optimization
passes and in the actual assembly. Both passes use the same preprocessing
flags. BL sets X30. Clang's static frame report includes any spill, so
there is no x64 return-address charge. The measured EFI bound was 2,224 of
4,096 bytes excluding firmware internals. The native bound was 240 of
16,384 bytes. See the [serial transcript and input hashes](../../boot/docs/README.md#armvirt-serial-checkpoint).

## Check guest portability

Run `make portable` with Python 3.9 or later and Clang supporting C23
and both Windows COFF targets. The check runs in `make test` too.
It needs no linker, emulator, firmware or Arm host. The measured run
used Apple Clang 21.0.0 (clang-2100.5.3.3).

The [inventory](../guest_sources.py) lists each guest C or assembly
unit by path, including the uploaded probes under `programs/tests`.
The [checker](../portable.py) walks visible directories for `.c`,
`.S` and `.s`. It skips host tools, hidden output and the host-only
test directories in display, HAL, microkernel and monitor. Headers
participate through their including source. A new unit, a removed
exception or overlapping classifications require an inventory update.

The common set covers [UEFI decoding and accounting](../../microkernel/docs/README.md#read-a-line-of-map),
[Process](../../microkernel/docs/README.md#follow-a-process-result),
[NVMe protocol](../../driver/docs/README.md#what-belongs-in-user-support),
bitmap text, key decoding, monitor buffers, hex input, byte streams,
transfer framing, [command decisions and PE checks](../../monitor/docs/program.md#how-the-target-participates). Each compiles with the
freestanding guest flags into a fresh temporary directory. Check the
first little-endian COFF word for AMD64 (`8664`) or ARM64 (`AA64`).
No object enters the guest build. The command prints the compiler,
per-target successes and each exception with its owner and reason.
The [negative cases](../test_portable.py) try an x86 fence on Arm,
a real object of the wrong machine type and an out-of-date inventory.

See the [shared decision](../../docs/adr/0001-guest-portability.md)
for the limits of this evidence. Run `make build` for the selected
port's stack checks and `make native` for protected execution and
storage behavior on Q35.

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
point. The output contains the loader, HAL, microkernel, monitor and bitmap renderer.

## See the assembly Clang wrote

After `make build`, run this from the repository root. It uses the build's
compiler settings and leaves a readable listing at `.build/loader.s`.

```sh
python3 -B - <<'PY'
from tools.ports import selected
from subprocess import run
port = selected()
run(port.cpu.compiler() + port.cpu.flags() + port.includes() + ["-Os", "-S", "boot/loader.c", "-o", ".build/loader.s"], check=True)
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
unresolved destinations. See the [first run](../../boot/docs/first-boot.md)
for the first measured inputs. Count call alignment, return addresses,
the switch to the kernel stack and one non-nesting interrupt. The 4 KiB
EFI budget covers our adapter. We assume firmware manages its own stack
and makes no callback into the image. This check depends on the current
Clang output and stubs. A general linker proof is still open under
[Spec 06 C6](https://github.com/Mega-DOS/MD-Design/blob/main/docs/specs/06-base-languages.md#c6--recursion-and-assembly).

### Stage 0 critical programs

[Spec 06 C1 and C6](https://github.com/Mega-DOS/MD-Design/blob/main/docs/specs/06-base-languages.md)
require a decision for every driver. The NVMe program runs in ring 3,
but access to the controller gives it authority over media. A programming
error could change persistent data. It therefore requires the same
call graph and stack checks as the privileged image.

| Critical output | Entry points | Stack budget |
| --- | --- | --- |
| Firmware loader | `efi_main` | 4 KiB on our side of the firmware boundary |
| Native kernel, HAL and monitor | `enter`, `irq_entry`, `spurious_entry`, `fault_entry` | 16 KiB per kernel stack |
| Ring transitions | `user_enter`, `timer_entry`, `stream_entry`, `exit_entry` and the [exception stubs](../../hal/switch.S) | 64 bytes parked on the caller's stack, up to 176 bytes on a separate 16 KiB entry stack |
| NVMe driver | `nvme_main` | 4 KiB including the initial 40 bytes |

The driver has its own graph. Four eight-byte argument slots plus a
return slot give the entry alignment a C function expects. The CPU
switches stacks when the driver enters the kernel. The build reports
the longest path for each output and stops before replacing the working
image if a bound is unknown or exceeds its budget. The operator's
uploaded examples have no device authority and are ordinary programs.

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

## How the driver enters the image

[build_driver](../build.py) compiles the NVMe driver as a separate x64
program and links it at the fixed user address. A [COFF check](../driver_objects.py)
verifies both machine fields, calls from protocol code to the three user
operations and the instructions at their definitions. The same check
runs on both CPU builds under `make portable` before any firmware is needed. The host refuses an
extra section, directories or an entry outside its one text page. The
generated header carries the machine code as constant bytes. Only the
[x64 port](../../hal/x86_64/execution.c) includes this header. It copies
the bytes to the user code page and supplies the entry offset to Process.
The kernel call graph has no call into the driver.

[The live test](../check_storage.py) identifies the namespace, faults
the driver on an unmapped page and tries again. It checks the live
admin mapping during the fault fixture. After each launch,
[QMP](../check_driver_dma.py) checks the registers and VT-d root. A
successful relaunch alone would miss stale permissions.

## How to check program diagnostics

`make native` runs the [MIX walkthrough](../../monitor/docs/program.md#keeping-diagnostics-separate)
on the disposable guest. The [program checks](../check_program_image.py)
compare the two exported files byte for byte and save the verified console
in `.build/diagnostics.png`. A short writer in either position exercises
`DUMP`. A separate producer ignores a failed diagnostic write and exits zero.

To inspect the grants while the program is still running, the checks
use a loop with the same launch arguments. QMP reads RDX and the launch
page through the active page tables, including unused slots after reuse.
The checks interrupt that loop with BREAK and release it with ABORT.

## How to check a chain of tools

`make programs` uses [build_programs.py](../build_programs.py) to build
the [ordinary C tools](../../programs/docs/README.md) separately from
the boot image. Both `make native` and `make test` do this automatically.
The [stream checks](../check_streams.py) boot a fresh Q35 guest, upload
the executables over COM1 and run two copies in succession before
exporting either result. The host compares the source and both results
with the original bytes.

See `.build/completion.log` for the producer plans, launch replies and
byte comparisons. In the three-byte output, two-byte log case, expect
`Diagnostics incomplete` followed by exit 0. The host saves `00 80 FF`,
interrupts the diagnostic dump and retries it for `52 75`. A subsequent
reader accepts only the artifact. The [suspension checks](../../programs/docs/README.md#exercise-the-failure-paths)
also compare the framebuffer with COM1 after a keyboard continuation.

## How to check native reads

`make native` runs a negative boot without NX and a VGA boot with process
tests, two interruptions of an uploaded loop and driver teardown checks.
See `.build/process.png` and `.build/read.png`. The [host](../check_storage.py)
compares every byte from `READ 0`, `READ 1`, `READ 2048` and `READ 135167` against
the same in-memory disk used to start the guest. Each success transfers
34 sectors of 512 bytes, covering the header, all 32 sectors of the
partition array and the requested block. The independent alternate
fixture selects namespace 7 and partition 7. It moves the primary array
to LBA 8 and the ESP to LBA 4096 and changes both GUIDs and the serial.
The first out-of-range block must cause zero media reads.

For the final test QMP adds an empty overlay to the temporary drive.
Change its backing to a second read-only copy with a different disk GUID
and recomputed primary and backup header CRCs. The same running guest
must reject the next result. Repeat in a fresh guest with an unchanged
disk GUID and a damaged entry array. Check write and discard counters above the
snapshot throughout. Comparing only the original host file would miss
writes absorbed by the snapshot.

## Follow a moved endpoint

`make test` also boots the same disk with NVMe in slot 3, VGA in slot 4,
then both changes together. [QMP and ECAM](../check_guest.py) identify the
endpoints independently. [Trace events](../check_dma.py) must name the
moved requester for both the successful transfer and the denied writes.
During a driver stop the host [walks the context table](../check_driver_dma.py)
and requires exactly one present requester. The default slot has no
grant after the move. Check the `PCI` lines after BREAK, native reads and
GO. An extra NVMe function or a PCIe bridge must reset before the prompt.

## Change the NVMe register placement

Run `make test-windows` for synthetic [BAR masks](../../hal/tests/test_bar.c),
[capabilities](../../hal/tests/test_msix.c) and [translation conflicts](../../hal/tests/test_window.c).
The last PCI run in `make test` sets `opt/ovmf/X-PciMmio64Mb` to 16384
and `nvme.msix_qsize` to 513. Check the `BAR` line against the preceding
runs. The assigned address must move, the size must grow and the
[QMP checks](../check_driver_dma.py) must still find just two device
pages in the driver window. Read the [grant rules](../../hal/docs/driver-dma.md)
before changing the supported hardware.

## How to check DMA isolation

Run `make dma` from MD-Core. `make test` includes these seven boots.
Use the [normal firmware and toolchain](../../README.md#run-the-monitor).
The reference run used QEMU 10.0.12 with its text trace backend,
`pc-q35-10.0`, TCG, one Nehalem CPU, 128 MiB RAM, Intel IOMMU and NVMe
at `00:01.0`. The runner prints the version and hashes of the image,
disk and firmware. Every boot uses a private disk snapshot.

QEMU may print a permission error and a message about fault compression.
Each denied 4 KiB write can produce many smaller faults. Expect two
denied commands. Check the [saved records](../../hal/docs/dma.md) for
their pages and requester. An emulator warning alone cannot pass the test.

Run `make test-console` for the [firmware resource cases](../../hal/tests/test_resources.c)
and a [scripted UART](../../hal/tests/test_uart_io.c). A stuck transmitter
must time out. On Q35 the [host adapter](../q35.py) verifies the serial
I/O range in QMP before using the scratch register. A checksummed SPCR
pointing at COM2 must stop the guest before the first prompt.

Run `make test-cpu` and `make test-windows` for
[processor refusals](../../hal/tests/test_capabilities.c) and narrow
[physical windows](../../hal/tests/test_window.c). These fixtures
supply register values. Q35 executes the real instructions and the
[guest checks](../check_guest.py) read CR0, CR4 and EFER through QMP.
Alongside Nehalem, Westmere runs the protected exit, fault and timer
tests. Five Nehalem boots separately hide NX, CLFLUSH, SEP, SYSCALL
and SSE2. Each trace must show firmware Identify and no native NVMe
retirement, VT-d register writes, translations or faults.

Run `make test-apic` for [alternate wiring](../../hal/tests/test_madt.c)
and [controller checks](../../hal/tests/test_apic.c). The [QMP checks](../check_apic.py)
compare the firmware records with the guest page tables and the controllers
at the prompt. Watch the active timer during a spinner, then check that GO
leaves every input masked with no pending vectors or countdown. The
[stale tick check](../test_switch.py) also tests the assembly guard. In
long mode, five hardware words, worst-case alignment and one saved RAX
cost at most 63 bytes on the interrupted kernel stack.

Run `make test-remapping` for [DMAR routing](../../hal/tests/test_dmar.c)
and [register layout](../../hal/tests/test_vtd.c) fixtures. These cover
relocation, reservations, ambiguous scopes and unsafe offsets. Live
machines can agree on one address while the host tests exercise others.

The [host check](../check_dma.py) compares three observations.

1. Read `STATUS` over COM1 and compare the framebuffer with that transcript.
   See `.build/dma.png`.
2. Through QMP, [find the remapper](../check_guest.py) by its
   `intel_iommu` memory region. Derive the two offsets from its registers
   and compare all three numbers with the guest's report. Inspect the
   retired queue entries, both marker pages,
   the controller, the root table and invalidation results. The device
   must be offline with bus mastering off and translation still enabled.
3. Open `.build/dma.trace` at `vtd_dmar_enable enable 1`. Earlier Identify
   commands belong to OVMF. Check which translations QEMU used, the
   three Identify commands, each fault and its acknowledgement, and the invalidation
   between the second and third commands. The parser expects the pinned
   QEMU event names and text format.

Then boot without the IOMMU, with `dma-drain=off`, with
`dma-translation=off`, with a device translation cache,
and with scalable mode. Each must
report its specific `STOP` over COM1 and reset without a monitor banner or
prompt. The runner treats a timeout or emulator startup failure as a failed
test.

Changing the serial by itself is valid. The alternate storage boot repeats
all three DMA checks with a 20-byte serial. The [storage checks](../check_storage.py)
then compare reads against the host and replace the running default
guest's backing with a changed disk GUID and a corrupted GPT entry array
in turn. Each replacement must name the conflict (disk GUID or invalid primary GPT) with no
data, writes or discards.

## How to check the display

`make test` removes COM1 twice. With VGA, the [pixel check](../check_screen.py)
requires the complete missing-console message on the dark red screen
in `.build/no-serial.png`. Without VGA, the CPU must still stop. Both
tests check for a masked halt in the actual EFI image through QMP and
reject a reset, timeout or firmware wait.

Run `make display` to attach the standard VGA device in slot 2.
[The runner](../q35.py) reads COM1 until the native prompt, then
[`capture`](../screen.py) asks QEMU for a screen dump on the private
socket. It saves the RGB pixels as `.build/live.png` at every prompt.
Reopen the image after a command if your viewer caches it. The emulator
stays headless. `make run` keeps the original serial-only fixture.

`make test` boots the same disk with several hardware configurations. The serial boot still takes
a deliberate NMI. An unexpected USB controller still stops startup.
The third boot adds 16 MiB VGA. The fourth gives the same adapter an
unsupported 8 MiB window. For these two boots the
[page-table walk](../check_guest.py) gets the device address from QEMU
and checks exactly which pages the CPU can reach.

On the supported boot, [check_screen.py](../check_screen.py) reconstructs
the text from the serial replies plus the submitted commands. It uses
the same glyph definitions and independently computes positions, colors,
scrolling and the cursor. Every RGB pixel must match at the initial prompt,
before `MAP`, after it scrolls and after another `HELP`. The test saves all
four captures in `.build/` and checks the [first lit dot](../../display/docs/README.md#how-do-you-draw-a-star)
directly in video memory. Both 1280 × 800 and 800 × 600 have independent
[worked layouts](../../display/docs/README.md#how-do-you-draw-a-star).
The test reads depth, stride and dimensions from the Bochs VGA interface
via QMP. It cross-checks the PCI windows against the QEMU memory tree.
To run with UTM's installed pair, use the `fw` path [above](#prepare-the-host)
and run `make test Q35_ARGS="--code $fw/edk2-x86_64-code.fd --vars $fw/edk2-i386-vars.fd"`.

## How to keep the demo guest on COM1

Run `make artifacts Q35_ARGS=--serial` or `make recovery Q35_ARGS=--serial`.
The checks still use the headless framebuffer. Once they pass, the runner
requests `BUFFERS` over COM1 and leaves the same guest at the prompt.
No graphical desktop is needed. Type `:quit` to exit.
For a fresh serial guest with an empty inventory, run `make run`.

The framebuffer captures test the guest's pixels. They cannot tell you
whether a separate host window successfully displayed those pixels.

## How the framebuffer reaches the Mac

The guest writes pixels into video RAM. [`capture`](../screen.py) asks
QEMU over QMP for a screen dump in a temporary file. The PPM header gives
the dimensions. Each pixel follows as three bytes, red, green and blue.
There are no character codes, fonts or cursor instructions in that data.

On macOS, [`MacView`](../window.py) uses the host Clang to build
[`mac_view.m`](../mac_view.m) as `.build/md-screen`. The viewer is a
separate AppKit process. Its two pipes are private to the host.

- Python sends `F`, two big-endian 32-bit dimensions (width then height)
  and exactly three bytes per pixel. Between images, `B` and `R` switch
  the title between a busy transfer and the normal ready state.
- A background reader assembles a full frame before handing it to
  AppKit's main thread. The view keeps that image for redraws. Nearest
  neighbor scaling keeps the guest's bitmap font sharp on Retina.
- AppKit sends ASCII keys back to Python. Only Python talks to QEMU,
  so the [PS/2 path](../keyboard.py) is shared with the headless tests.

To check presentation, run `make keyboard` and look for the banner in
the actual window. Type `HELP` there, then `STATUS` in the terminal.
Both replies should appear in both places. A successful headless pixel
comparison alone cannot detect a blank host window.

## How to try the keyboard

`make keyboard` opens a [desktop window](../window.py). On macOS it uses
AppKit. Other hosts use Python's `tkinter`. The emulator still uses
`-display none`. The window sends [key events](../keyboard.py) to
QEMU over the same private socket and reads the actual screen pixels
back. It never draws a letter of its own. The terminal remains available
for COM1 commands and the host controls `:break` and `:quit`.

In the window, type `HELX`, Backspace, `P` and Return.
The host maps each printable character to a US key and optional Shift.
QEMU's [input-send-event](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html#command-input-send-event)
delivers presses and releases. The guest must handle the resulting
[PS/2 interrupts](../../hal/docs/README.md#how-the-keyboard-wakes-the-cpu),
select the right line buffer, erase the X and paint the P.

The fifth boot in `make test` runs the [keyboard checks](../check_keyboard.py)
without opening a window. Look at `.build/typo.png` and `.build/edited.png`
to see the change before Return. The test waits for the expected pixels
because an unfinished line produces no serial reply. See `draft-scroll.png`
for the local draft after `MAP` and `shared-replies.png` for the reverse
case with a serial draft interrupted by local `HELP`. It also tries to
assemble a scratch write from two different devices and reads guest
memory directly to check the result. The [buffer checks](#how-to-check-buffer-storage) use boots six and seven.

Run `make test-keys` for the [scan-code checks](../../hal/tests/test_keys.c)
alone. These exercise modifier releases, extended keys, Pause and errors
using host arrays.

## How to check buffer storage

Run `make test-buffers` for the [host tests](../../monitor/tests/test_buffers.c).
They keep one page live while reusing every other page, read back the
bytes and try an expired ID after reusing its name and storage.

The sixth `make test` boot [operates the buffers](../check_buffers.py)
from the keyboard and COM1. It saves `.build/buffers.png`. A temporary
QEMU memory snapshot locates the actual five-byte result inside the image.
The test checks that physical writes to that address fail, then drops
the buffer and reads the released pages back as zeroes. It leaves another
buffer live when QEMU exits. The seventh boot starts a fresh guest
without the i8042 controller and verifies an empty inventory, the full
2 MiB pool, serial control and VGA output.

### How to check EXAM

The buffer boot also compares [`EXAM`](../../monitor/docs/operator.md#examine-memory)
with known bytes and saves `.build/exam-scratch.png`. It checks the final
scratch byte and both invalid neighboring addresses. The [artifact
boot](../check_artifacts.py) saves `.build/exam.png` after displaying
a page crossing, an interrupted prefix and the boot image. Both compare
the text on COM1 and the actual framebuffer. Look for the literal star
in `EXAM ALL 2A` and the separate prompt after the last row.

## How to replace a broken connection

Run `make recovery` for just the eighth boot. The [test](../check_recovery.py)
cuts an upload after five bytes, damages a frame delimiter, sends a wrong
checksum and attempts ten bytes into nine. It also submits a bad first
byte on a replacement link. Every failed upload must remain incomplete.
Compare `.build/interrupted.png` with `.build/recovery.png`. The host
checks scratch memory before and after the same `POKE` on either side of
recovery. It also checks a payload containing all 256 values in RAM.

Follow [`Console.reset_link`](../q35.py). The sender stops and the
[UART scratch register](../../hal/docs/README.md#why-a-fifo-flush-isnt-enough)
shows that the guest is discarding traffic. The host creates a new
private pair of connected sockets. QEMU runs in a separate process.
Passing the number of our file descriptor would tell QEMU to look up an
unrelated entry in its own table. Instead, Unix `SCM_RIGHTS` transfers
the open socket through the existing QMP connection. QEMU names its end
`fresh` with [`getfd`](https://github.com/qemu/qemu/blob/v10.0.0/qapi/misc.json#L237-L256).

[`chardev-change`](https://github.com/qemu/qemu/blob/v10.0.0/chardev/char.c#L1058-L1141)
attaches that socket to COM1. The host closes its old endpoints, clears
its read buffer, signals the guest and waits for the UART flush. Only
then does `recover` send ENQ and require precisely ACK and a star.
No VM reboot, network listener or shared socket file is involved.
A failed switch or handshake stops the runner. Never resume sending
command text over an uncertain link.

Run `make test-transfer` for the [C checks](../../monitor/tests/test_transfer.c)
and [host file protocol checks](../test_artifacts.py).
The C checks inject BREAK and the UART framing-error bit at each cut in the
24-byte example. The live QEMU test sends a real line BREAK through QMP
and corrupts ETX on the wire. A bad frame delimiter tests the protocol
parser. The bit injection separately tests the UART status decoder.

## How to check file transfers

`make artifacts` runs just the ninth boot. [The test](../check_artifacts.py)
loads the same EFI file the disk builder received, then compares its bytes
with a fresh export. It also checks literal control bytes, zero length,
excess capacity requests, a skipped index and a swap of two blocks whose
individual checksums still match. Two [pixel checks](../check_screen.py)
save `.build/round-trip.png` and `.build/artifacts.png`.

Follow [`file_command`](../artifacts.py) from the [operator example](../../monitor/docs/operator.md#transfer-host-files).
The host checks the name and handles paths itself. Its largest input is
the guest's entire 2 MiB pool. Reading one extra byte detects an oversized
file before issuing `LOAD`. The [guest](../../monitor/docs/README.md#follow-a-file-through-com1)
also checks the exact reservation. The Python client and guest implement
the checksums independently.

On export, the readiness line and the first bytes of a frame may arrive
in one read. [`Console.take`](../q35.py) consumes exactly the requested
count and saves any excess. The client verifies the result, writes it
inside a temporary directory next to the destination and acknowledges
it. After the guest prompts, `os.link` publishes that same file under the
requested name. This requires a host filesystem supporting hard links.
A collision leaves the existing destination alone. Any failed delivery
can be retried from the original buffer.

In [the keyboard window](../window.py), one worker owns both serial I/O
and QMP while moving files. The UI keeps handling window events and terminal
`:break`, but suspends keyboard injection and screenshots. A cancellation
request reaches the worker between records while the guest is waiting.
It sends a real BREAK, replaces COM1 and verifies the handshake before
handing the connection back to the window.

[The documentation test](../test_docs.py) follows local links and checks
heading fragments as part of `make test`. Run it alone with
`python3 -B tools/test_docs.py` when editing the reading guides.

Next, [trace the first and last firmware calls](../../boot/docs/README.md).
