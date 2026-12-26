# Temporary Q35 entry

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

This disposable developer disk uses the fallback EFI file. The loader, HAL,
microkernel and monitor link into one relocatable PE32+ application. Never
install it or boot it on physical hardware. It assumes trusted OVMF, QEMU's
single-CPU Q35 fixture and no other OS. There is no startup process, installer,
native media write, firmware callback after exit or path from an installed system.

[Trace an EFI call in C and assembly](docs/README.md) or return to the [context map](../CONTEXT-MAP.md).

## Private boundary for the first prompt

The temporary record has its own magic, version, length and explicit armed
value. This experiment leaves the installed [MDBH contract](https://github.com/Mega-DOS/MD-Design/blob/main/docs/specs/04-execution-abi.md#a4--handoff-directory)
unchanged. No installed boot flags can select this path. See [boot review #11](https://github.com/Mega-DOS/MD-Design/issues/11).

On successful ExitBootServices the adapter disables maskable interrupts,
clears DF and switches to the image's dedicated 16 KiB stack. Call kernel_entry
in 64-bit ring 0 with RCX = physical address of the record and RDX = byte
length. RSP is 16-byte aligned before CALL with 32 bytes of home space.
The whole temporary image uses Clang's x64 COFF calling convention and
fixed-width fields. No arguments live in vector registers. No return.

Keep the firmware identity mappings until the HAL owns the exception tables
and switches CR3. Use 4 KiB supervisor pages for the image with write
protection and NX, omitting guards below the bootstrap and emergency
stacks. Map two interrupt-controller pages and, when validated, the pages
covering the [visible screen](../hal/docs/README.md#which-video-pages-are-safe). Preserve the final
firmware map, including firmware I/O storage. The [bounded NVMe check](../hal/docs/dma.md) precedes user work.
Only the [built-in driver](../driver/docs/README.md) can request a new NVMe binding. [Ring 3 tests](../hal/docs/user.md) use preallocated pages.

## What earns the prompt

- The loader uses [UEFI Block I/O](https://uefi.org/specs/UEFI/2.11/13_Protocols_Media_Access.html#block-i-o-protocol)
  to record the GPT disk GUID from the parent of the loaded ESP. Save the
  NVMe and partition device path, loaded file path, BootCurrent if present,
  ACPI root address and final memory map. These observations confer no disk
  access. The HAL checks the [ACPI directory and PCI window](../hal/docs/README.md#where-the-pcie-window-came-from) before device takeover.
- Reserve the whole image including five physically backed guard slots. Keep
  firmware reservations, boot services storage, page tables and old queue
  memory outside the native mapping. The [Q35 profile](docs/README.md#what-survives-the-memory-map) supplies one 128 MiB bank
  with the Q35 legacy holes charged to retained memory. No allocator runs.
- While still on the firmware identity map, enumerate the single root bus.
  Allow the Q35 chipset, its empty SATA controller, one QEMU NVMe and
  optional QEMU standard VGA in slot 2. Check the [copied graphics mode](docs/README.md#where-the-screen-description-comes-from)
  against the VGA memory window. Leave an unsuitable display unmapped.
  On this [QEMU model](https://github.com/qemu/qemu/blob/v10.0.12/hw/nvme/ctrl.c#L7149-L7210)
  disabling the controller drains namespaces and retires queues. Require CC
  clear, RDY and CFS clear, and read back the cleared PCI bus-master bit.
- Enable VT-d before restarting the controller with fresh admin queues.
  Require one permitted Identify and two denied writes, including a retry
  after revocation. Stop NVMe again and invalidate all device mappings.
  Leave NVMe offline and unmapped. Unknown hardware or failed takeover goes
  to the independent Q35 reset port. The runner exits on reset.
- The HAL has its own GDT, IDT and TSS before replacing CR3. Separate stacks
  handle ordinary exceptions, double fault and NMI. A fault resets this guest.
  The UART and optional PS/2 keyboard interrupts use the bootstrap stack.
  Enable maskable interrupts
  only in the idle wait. Preserve line errors even while polling for transmit
  space. The rest of the image has no direct COM1 register access.

The host [build check](../tools/build.py) reads unoptimized LLVM IR for
cycles, counts Clang's static frame reports and follows calls in the
assembly passed to Clang. It checks the hand-written stubs against their
declared transfers and frame budgets. Include return addresses, alignment,
the one-way stack switch and one non-nesting IRQ. The 4 KiB EFI allowance
covers our adapter only. Trust firmware's own stack use and assume no
callback into the image. This tool is specific to these Clang outputs and
stubs. A general linker proof including firmware and generated code remains
open under [06 C6](https://github.com/Mega-DOS/MD-Design/blob/main/docs/specs/06-base-languages.md#c6--recursion-and-assembly).

## First serial run

One measured run used Apple Clang 21.0.0, LLD 19.1.7 from Zig 0.14.1,
Python 3.9.6 and UTM's QEMU 10.0.12 with TCG, one Nehalem CPU,
`pc-q35-10.0`, Intel IOMMU, 128 MiB RAM, NVMe at 00:01.0 and COM1.
The [runner](../tools/q35.py) prints the firmware, variables, EFI and GPT
hashes. The EFI file was 11,776 bytes with SHA-256
`9b45268c0f7c55494761cc99c7a5de5ffde49afed6284148c1ab7ae9c1e1d4ee`.

| Observation | Result |
| --- | --- |
| Launch through native prompt | 1.106 s host elapsed |
| HELP, TEST FAIL, HELP through next prompt | 0.81, 0.54, 0.24 ms host round trips on one boot |
| 32,768 physical frames | 20,440 conventional, 49 image, 12,279 retained |
| Inside the image | Seven active page tables from eight reserved, four 16 KiB stacks with guards, one 4 KiB scratch page |
| Static cross-build estimates | 184 bytes EFI adapter, 831 bytes bootstrap including IRQ, 151 bytes IRQ alone, 183 bytes emergency entry |
| NVMe takeover | CC 0x460001 to 0, PCI command 7 to 3, CSTS 0 after reset |

`make test` writes the boot paths and physical map to `.build/handoff.txt`.
The [guest checks](../tools/check_guest.py) walk the actual page tables
through QMP, inspect NVMe and PCI registers, and read back both ends of
the scratch page. They distinguish BREAK from NUL, verify the prompt
survives a short write, and inject an NMI to exercise emergency reset.
Adding an unexpected xHCI controller to the same disk must produce a
specific stop and no prompt.

These measurements describe the [first native run](https://github.com/Mega-DOS/MD-Design/blob/main/docs/first-run-review.md#first-native-round-trip).
Today's [DMA check](../hal/docs/dma.md) also masks the interrupt pin,
so the final PCI command is now `403` in hex. It exercises the disposable
emulator only. Storage durability, physical controller fencing and
isolated user execution still require separate work.
