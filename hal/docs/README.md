# What the HAL changes on the PC

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

[Context map](../../CONTEXT-MAP.md) · [Previous · Startup checklist](../../microkernel/docs/README.md)

## Where the CPU goes on a fault

Suppose the CPU touches an unmapped address. A page fault interrupts the
instruction. The CPU needs a handler address and a usable stack even if
the original stack was the problem. [protection.c](../protection.c) builds
three structures for this purpose.

| Structure | How the CPU uses it |
| --- | --- |
| Global descriptor table (GDT) | Select the kernel code and data segments and find the task state segment. |
| Task state segment (TSS) | Find independent stack tops in its interrupt stack table (IST). |
| Interrupt descriptor table (IDT) | Use an event number, called a vector, to look up a code selector, entry address and stack choice. |

Follow `install_exceptions` into `load_descriptors` in [entry.S](../entry.S).
The assembly loads the new tables. The unusual `lretq` consumes an address
and a code selector the routine just pushed. Execution continues at
`.Lreload` under the new code segment.

Now follow vector 2, a non-maskable interrupt (NMI). Its IDT entry selects
IST slot 3. The CPU switches to that stack before entering `fault_entry`.
The handler aligns the stack and calls `stop`. The
[guest test](../../tools/check_guest.py) injects this event after normal
commands and waits for the diagnostic and reset.

## Why stop the disk before changing mappings?

A disk controller can move data directly into RAM. CPU page permissions
alone cannot stop that. Even after firmware exits, NVMe may still have
its old work queues. [q35.c](../q35.c) finds the controller through PCI
configuration ports, reads its register address and asks it to disable
itself. It checks the result and clears permission to initiate bus transfers.

The [measured register values](../../boot/README.md#first-serial-run) come
from this particular emulated device. The monitor retains those values so
`STATUS` can report them after the controller's registers disappear from
the CPU's address space. The native guest leaves the disk offline.

## How a page becomes inaccessible

A virtual address names a byte from the CPU's point of view. A physical
address identifies the destination in RAM or a device. A page table relates
the two and sets permissions. Here we keep the numbers equal wherever we
allow access. This is an **identity mapping**.

In [`map`](../protection.c), follow the example address `0x12F02A`.
At shifts 39, 30 and 21 the three table indices are zero. At shift 12,
the final index is `0x12F`. The bottom twelve bits select byte `0x02A`
within the page. If an entry is absent the CPU faults instead of accessing
the byte. This is how the unused page below each stack acts as a guard.

The four groups of instructions in `protect_image` enable execute-disable
permissions, enforce write protection in kernel mode, discard global
translations and install the new root in register CR3. The next instruction,
current stack, tables and fault handlers must all remain reachable.
`make test` reads CR3 and walks these tables independently from the host.

## Which video pages are safe?

The firmware record claims that a display starts at a physical address.
Before allowing writes, [`display_bar`](../q35.c) checks the QEMU standard
VGA device in PCI slot 2. It disables bus mastering, then temporarily
turns off the device's response to memory addresses. That lets the HAL
measure the first base address register (BAR0) without moving a live
window over another device.

Write all ones, read back the address bits, then restore and verify the
old base before turning memory decoding back on. The pinned 16 MiB
window returns `0xFF000000` after dropping the four attribute bits.
The 24 low zero bits mean 2²⁴ bytes per aligned window. The guest never
needs the adapter to initiate transfers.

[`video_span`](../video.c) requires the firmware base to match that
window and accepts direct RGB or BGR pixels. A row can have padding.
With a width of 14 and stride of 16, three visible rows need
`(2 × 16 + 14) × 4 = 184` bytes. The validator subtracts the final row
and divides the remaining space by the stride before multiplying.
Even very large input values cannot wrap a large request into a small one.

On our 1280 × 800 guest the last pixel ends at byte 4,096,000.
[`protect_image`](../protection.c) maps 1,000 writable, supervisor-only,
non-executable 4 KiB pages at `0x80000000`. Video memory lies outside the
128 MiB RAM ledger. The extra page tables live inside the guest image.
The display boot used ten tables and the serial boot seven, both from
seventeen reserved slots.

An absent or unsuitable mode leaves the surface empty. The same monitor
then operates over COM1 alone. To follow a pixel store, continue to the
[bitmap renderer](../../display/docs/README.md).

## How a byte wakes the CPU

COM1 is the first serial port. Its UART chip sends and receives bytes.
[serial.c](../serial.c) can poll the chip by reading a status register,
but constantly polling an idle keyboard would keep the CPU busy.

1. When there is no input, `serial_read` enables ordinary interrupts and
   halts. The exact instruction pair matters. See the comment beside `sti`.
2. The UART signals interrupt line 4. The I/O Advanced Programmable Interrupt
   Controller (APIC) routes the signal to the CPU's local APIC, which
   delivers vector `0x44`.
   The vector number and the physical line number serve different purposes.
3. The CPU saves its return state. [`irq_entry`](../entry.S) saves the
   registers a C call could overwrite and calls `serial_interrupt`.
4. The handler saves line errors, acknowledges the interrupt and returns.
   `iretq` restores the CPU's interrupted state. The waiting code now checks
   status again and reads the data byte.

Why save line errors? Reading status can clear the BREAK indication. Even
a check for transmitter space can consume it. The HAL preserves the flag
so a [BREAK](../GLOSSARY.md) still differs from receiving a zero byte.

For instruction details see the [Intel manuals](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html),
volumes 2 and 3. The [serial experiment](https://github.com/Mega-DOS/MD-Design/blob/main/research/serial-break.md)
explains the Q35 observations behind this code.

Next, [follow that byte into a command](../../monitor/docs/README.md).
