# Follow one firmware call from C to assembly

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

[Context map](../../CONTEXT-MAP.md) · [Previous · Building the disk](../../tools/docs/README.md)

## Where execution starts

OVMF is the guest's implementation of UEFI, the interface between firmware
and a boot program. Firmware finds `\EFI\BOOT\BOOTX64.EFI`, places the image
in RAM and starts [`efi_main`](../loader.c). Look near the **bottom** of
that file. The linker put the address of this function in the executable
header. There is no C library startup routine.

The CPU is already executing 64-bit code. A register is a small storage
location inside that CPU. The first two registers that matter here are
`RCX`, holding a handle for this image, and `RDX`, pointing to the system
table. The [x64 calling convention](https://uefi.org/specs/UEFI/2.11/02_Overview.html#x64-platforms)
lets the C compiler receive them as the arguments `image` and `system`.

## Where the disk information comes from

Follow `boot_source` in [loader.c](../loader.c). A **handle** here is a
firmware identifier, distinct from a [kernel handle](../../microkernel/GLOSSARY.md). Asking for a **protocol** by its 16-byte identifier
(GUID) gives us a particular interface on that handle.

1. The loaded-image interface tells us which file firmware loaded and
   which device supplied it. Copy both paths into the [handoff](../stage0.h).
2. The device path ends in the EFI System Partition (ESP). In `disk_source`,
   temporarily hide that partition node in our copy to find its parent disk.
3. The firmware [Block I/O protocol](https://uefi.org/specs/UEFI/2.11/13_Protocols_Media_Access.html)
   reads the disk's second sector. Its [GPT header](https://uefi.org/specs/UEFI/2.11/05_GUID_Partition_Table_Format.html)
   identifies the disk. Save the 92-byte header, disk GUID and whole-disk
   block count. The same sector number relative to the partition would
   point somewhere else.

Try `MAP` later. Its first three lines came from these reads. They survive
because the loader copied bytes while the firmware interfaces were valid.

## Which controller did firmware use?

Read the `Device path` line of `MAP`. The [route parser](../route.c)
walks the copied bytes, checking each node’s type and length before
reading its payload. The supported ACPI root (PNP0A03, UID zero) identifies
Q35 segment zero and bus zero. The PCI node has two bytes after its header.
The function comes first. With bytes `00 03`, the device is in slot 3.

A single NVMe namespace node, a GPT hard-drive node and End Entire must
consume the rest of the path. The root and PCI hop select a candidate.
The [board](../../hal/q35.c) must independently enumerate the same
controller before enabling DMA. The [monitor](../../monitor/disk.c)
checks the matched requester and disk evidence again before returning
bytes from a native read. Run `make test-route` for truncation, extra
nodes, wrong functions, overflow and a mismatched requester.

## When the serial console is missing

On Q35 the first read of the designated COM1 line status register can
show a floating bus. Stage 0 then stops before disk discovery, without
touching any UART configuration. Passing this early check still requires
the complete native probe and board authorization before the prompt.

While firmware still owns the screen, the [loader](../loader.c) asks
its Graphics Output Protocol to fill the display and draw
`STOP  Stage 0 requires a serial console`. The [shared font](../../display/font.h)
uses one tile per character. The [Blt operation](https://uefi.org/specs/UEFI/2.11/12_Protocols_Console_Support.html#efi-graphics-output-protocol-blt)
accepts the same blue, green, red and reserved bytes on either target.
No framebuffer address is used. The CPU halts even with no display or
if a drawing call fails.

ArmVirt has no early port to sample. If the first firmware map and
device tree cannot establish a safe board and serial binding, the
loader can show a corresponding error on an available firmware display.
The normal serial-only Arm fixture has no display. In a separate
virt-10.0 check, removing `stdout-path` and attaching a VirtIO GPU
produced `STOP  Cannot verify board or serial console` at 800 by 600.
The same firmware provided no graphics protocol for `ramfb` alone.
After any exit attempt a failure can only halt or use a proven native
path. No boot service is safe then.

## Where the screen description comes from

Follow `display_source` in [loader.c](../loader.c). The optional
[Graphics Output Protocol](https://uefi.org/specs/UEFI/2.11/12_Protocols_Console_Support.html#efi-graphics-output-protocol)
describes the mode firmware is already using. On this board at most one
display matters. The loader asks UEFI to locate the protocol by GUID.

At `firmware_locate_protocol` in [efi.S](../efi.S), RCX points to that GUID.
RDX is zero to start a fresh search. R8 points to the C variable where
firmware will store the result. The assembly jumps through byte 320 of
the boot services table. Firmware uses the return address Clang already
put on the stack.

Follow the result to `mode`, then `mode->info`. Copy the physical base,
byte extent, width, height, pixels per scan line and format. A missing
interface leaves a zero extent. This is version 3 of the private Stage 0
record. The [HAL](../../hal/docs/README.md#which-video-pages-are-safe)
checks those numbers after exit. No firmware pointer goes with them.

## The last two firmware calls

Look for `firmware_map` followed by `firmware_exit(image, key)`.
[GetMemoryMap and ExitBootServices](https://uefi.org/specs/UEFI/2.11/07_Services_Boot_Services.html)
form a pair. The first returns a description of memory and a key for that
version of the map. The second checks the key. If the map changed, the
loader can ask for a fresh one. Three attempts bound the loop.

Now open [efi.S](../efi.S) at `firmware_exit`. The C declaration tells Clang
how to call the function. The assembly label supplies its body. Read the
two instructions in [AT&T operand order](https://sourceware.org/binutils/docs/as/i386_002dVariations.html).

| Source | What the CPU does |
| --- | --- |
| `mov boot_services(%rip), %rax` | Locate the global relative to the next instruction. Copy the table pointer stored there into register RAX. |
| `jmp *232(%rax)` | Add **232 bytes** to the table address, read the function pointer there and jump to that address. |

Why 232? The [UEFI boot services table](https://uefi.org/specs/UEFI/2.11/04_EFI_System_Table.html)
starts with a 24-byte header. On x64 the 26 slots before
`ExitBootServices` occupy another 208 bytes. Firmware fills the slot with
the actual function address. The stub leaves the image handle in RCX and
the key in RDX.

Why jump? Clang already emitted a call to our stub. That call saved the
address of the next C instruction on the stack. A jump adds nothing to
the stack. Firmware can return straight to that address with its status
in RAX. This matters for `firmware_map` too. Its fifth argument lives on
the stack after the [four reserved argument slots](https://learn.microsoft.com/en-us/cpp/build/x64-calling-convention).

## What survives the memory map

[The decoder](../map.c) accepts complete version 1 descriptors with an
eight-byte aligned stride large enough for the known prefix. It keeps
runtime pages reserved even when a descriptor calls them conventional.
The monitor reads the same saved bytes for `MAP`.

The image owns the entire handoff, including the path copies and map
buffer. It stays live for this boot. The Q35 board follows the physical ACPI
root only during [startup discovery](../../hal/docs/README.md#where-the-pcie-window-came-from),
while the inherited map still covers retained tables. It never calls
through expired firmware handles. No later step reclaims tables, firmware
stacks or queue storage based on that address.
The private record expires at the [bootstrap boundary](https://github.com/Mega-DOS/MD-Design/blob/5451a303d4868f66b2612000a5c56ba2c9e86317/docs/specs/04-execution-abi.md#bootstrap-handoff)
when we load a startup process or try a separately built kernel.

See [physical accounting](../../microkernel/docs/README.md#read-a-line-of-map)
for the [board memory profile and page ledger](../../microkernel/GLOSSARY.md), coverage checks and host fixtures.

## Private boundary for the first prompt

The disposable Q35 disk combines the loader, HAL, microkernel and monitor
in one relocatable PE32+ application. Boot it only in QEMU with trusted
OVMF, a single CPU and a private disk. The loader uses the fallback EFI
path. There is no installer or native media write path.

The temporary record has its own magic, version, length and explicit armed
value. This experiment leaves the installed [MDBH contract](https://github.com/Mega-DOS/MD-Design/blob/main/docs/specs/04-execution-abi.md#a4--handoff-directory)
unchanged. No installed boot flags can select this path. See [boot review #11](https://github.com/Mega-DOS/MD-Design/issues/11).

The x64 build uses Clang’s COFF calling convention with fixed-width
fields. The stack switch passes no arguments in vector registers.
After the switch, `kernel_entry` receives the physical record address in
`RCX` and the byte count in `RDX`. It runs in ring 0 and never returns.

## The first call on our own stack

On success firmware returns to the C loader. From there, `enter` in [takeover.S](../../hal/x86_64/takeover.S)
receives a third argument in `R8`, the aligned top of the new 16 KiB stack.
It masks ordinary interrupts, clears the direction flag and loads RSP
with the high end of the new stack. RSP is the stack pointer. A push
moves it down toward lower addresses.

`sub $32, %rsp` reserves four eight-byte slots. The dollar sign makes 32
a literal. The four slots keep the stack 16-byte aligned before the call.
This time we **do** want `call` because the new stack has no
return address yet. If the kernel ever returns, `ud2` deliberately faults.

Next, follow [the kernel startup checks](../../microkernel/docs/README.md).
The old firmware page tables are still active at this point.

## ArmVirt serial checkpoint

Run `make arm` with the [Arm host prerequisites](../../tools/docs/README.md#boot-the-arm-checkpoint).
This builds MD-Core from source, boots the good disk twice and boots a
separate invalid handoff once. The [earlier UEFI experiment](https://github.com/Mega-DOS/MD-Design/blob/5451a303d4868f66b2612000a5c56ba2c9e86317/research/small-uefi.md#repeat-the-experiment)
provided the machine settings, disk layout and UART polling example.
This run uses UTM 5.0.9's ArmVirt firmware. The firmware pair differs
from the upstream EDK II pair used for the experiment's main table.

1. [ArmVirt](../../tools/virt.py) loads `EFI/BOOT/BOOTAA64.EFI` from the
   disposable NVMe GPT disk. The [loader](../loader.c) records the
   loaded-image paths and reads the parent disk GUID through firmware.
   The loader selects one [device tree](../../hal/GLOSSARY.md) by GUID.
   The first [UEFI memory map](../map.c) must place the tree entirely
   within boot services data or ACPI reclaim storage. The actual ArmVirt
   allocation was 1,052,672 bytes of boot services data.
2. The [Arm service stubs](../../hal/aarch64/efi.S) preserve X0 through X7
   and the return address in X30 while X16 selects the service. The
   display error path passes the last two Blt arguments on the stack. The loader
   makes at most three map and exit attempts, retrying only a stale key.
   Between map and exit the [board](../../hal/virt/binding.c) uses only
   preallocated storage. It decodes the tree once, clears its address and
   checks the UART against each fresh map. A stale key never authorizes
   another tree access. No boot service is called after success.
3. [The CPU stub](../../hal/aarch64/takeover.S) masks exceptions and
   switches SP to the aligned top in X2. X0 and X1 carry the private
   handoff pointer and length. [Native entry](../../hal/virt/start.c)
   checks its stack, the record, the exact fallback file, NVMe namespace,
   disk and partition GUIDs. It uses the [shared ledger](../../microkernel/memory.c)
   with the discovered RAM banks and reservations. Firmware retains the
   second flash bank and the PL031 clock. Their disabled nodes bound
   the external MMIO descriptors. Neither device is touched.
4. The [Arm CPU](../../hal/aarch64/cpu.h) uses the current exception
   level's address translation instructions to check read and write
   access without touching the UART. Both [PAR_EL1 results](https://support.arm.com/documentation/ddi0601/2022-06/AArch64-Registers/PAR-EL1--Physical-Address-Register)
   must name the original page with Device attributes.
5. Native code [polls the selected PL011](../../hal/virt/pl011.h) up to
   100,000 times for each byte. A full FIFO at the limit ends the attempt.
   An unsafe binding never reaches a register. The guest prints and parks
   with WFE. It retains the inherited translations, storage queues and
   reservations. No page is reused. The guest makes no native NVMe
   transfer. SMMUv3 is present but its isolation is untested. Interrupt
   delivery, user mode and the interactive monitor remain future work.

The [tree reader](../../hal/virt/tree.c) accepts FDT version 17 up to
2 MiB. It follows absolute paths and aliases from `/chosen/stdout-path`,
checks each parent bus translation and requires an enabled PL011.
Only one aligned 4 KiB UART page outside RAM, firmware ownership and
other devices' address ranges is supported. The reader bounds work at
128 nodes, 16 levels, 64 properties per node and 16 RAM tuples. Adjacent
tuples combine so a UEFI descriptor may cross the join. Dynamic reservations
are unsupported. Four banks and eight page-rounded board reservations fit
the [memory profile](../../microkernel/memory.h). The 128 MiB total,
NVMe boot fixture and CPU model remain requirements of this test.
The addresses below come from the guest's tree. The host independently
checks each successful report against the CPU view of QEMU's memory map.

Both measured boots gave this serial report. The 64 bytes are the stack
depth sampled in native entry. The static maximum includes its callees.

```text
UEFI revision 131142 firmware 65536
Native EL1  stack used 64
MD-CORE AArch64 virt-10.0 DT PL011 base 9000000 bytes 4096
Boot NVMe GPT EFI/BOOT/BOOTAA64.EFI
RAM base 40000000 pages 32768 conventional 24995 image 21 retained 7752
MD-CORE ARM POST-UEFI OK
```

The invalid image changes only the handoff version in the loader.
It must produce `MD-CORE ARM HANDOFF REFUSED` and no success marker.
The [host tests](../../tools/test_virt.py) reject firmware-only output,
truncated reports and inconsistent page totals.

### Measured Arm inputs

QEMU 10.0.12, TCG, `virt-10.0`, one Cortex-A53, 128 MiB, GICv3, ACPI
off, SMMUv3 with default bypass disabled, PL011, NVMe at 00:01.0 and
no network. The host log records the full invocation and SHA-256 values.

| Input | SHA-256 |
| --- | --- |
| UTM Arm engine | `f224276c2c1900979c82c588295edb131421d86add5513374026362fcc8a1337` |
| ArmVirt code | `ee769c4bf42a5350d33345fc1b16d00156fe0c25fb3c68debd003bd844e4e3fa` |
| Private variables template | `7b0a7f26192011e6e98c770694269b40f8b70620ca58fc4973a232fb223600d5` |
| Native EFI application | `dc8e39a4d6fb1cfa51f79378b44e2cf7a3156f99cb05eea8c815249ebc7437f8` |
| GPT disk before boot | `641253df4f4e15fe1e18fe4e480e698c3b6a81d7895784f62543619b4d73b8d7` |
