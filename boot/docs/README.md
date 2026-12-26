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
   identifies the disk. The same sector number relative to the partition
   would point somewhere else.

Try `MAP` later. Its first three lines came from these reads. They survive
because the loader copied bytes while the firmware interfaces were valid.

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
interface leaves a zero extent. This is version 2 of the private Stage 0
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
buffer. It stays live for this boot. The Q35 ACPI root address is a
record of discovery only. No later step follows firmware handles or
reclaims tables, firmware stacks or queue storage based on that address.
The private record expires at the [bootstrap boundary](https://github.com/Mega-DOS/MD-Design/blob/5451a303d4868f66b2612000a5c56ba2c9e86317/docs/specs/04-execution-abi.md#bootstrap-handoff)
when we load a startup process or try a separately built kernel.

See [physical accounting](../../microkernel/docs/README.md#read-a-line-of-map)
for the [board memory profile and page ledger](../../microkernel/GLOSSARY.md), coverage checks and host fixtures.

## The first call on our own stack

On success firmware returns to the C loader. From there, `enter` in [takeover.S](../../hal/x86_64/takeover.S)
has a different job. Follow its three arguments in the
[entry contract](../README.md#private-boundary-for-the-first-prompt).
It masks ordinary interrupts, clears the direction flag and loads RSP
with the high end of the new stack. RSP is the stack pointer. A push
moves it down toward lower addresses.

`sub $32, %rsp` reserves four eight-byte slots. The dollar sign makes 32
a literal. This time we **do** want `call` because the new stack has no
return address yet. If the kernel ever returns, `ud2` deliberately faults.

Next, follow [the kernel startup checks](../../microkernel/docs/README.md).
The old firmware page tables are still active at this point.
