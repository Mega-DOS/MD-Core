# A temporary NVMe binding on Q35

*Mega-DOS contributors and OpenAI Codex.*

The [startup proof](dma.md) leaves translation enabled and the VT-d root empty.
The HAL retains that root, the matched PCI requester and the physical address of
BAR0. Each driver run starts with a stopped controller. The fixture has one
CPU, one requester with a binding and no device translation caches.

## Bind before dispatch

How much of a controller can the driver reach? A **base address register**
(BAR) tells the CPU where the device responds. Its address alone tells us
neither the length nor which pages are safe to share.

At takeover [q35.c](../q35.c) disables bus mastering, masks the interrupt
pin and turns off memory decoding. Writing ones to both halves of the
64-bit BAR0 exposes its size mask. Restore and verify both halves before
restoring decode. The [range check](../q35/bar.c) requires a nonprefetchable,
naturally aligned power-of-two aperture within the CPU width and the first
512 GiB. It must miss RAM, the private process window, ECAM, chipset registers,
the VGA windows and SATA registers. Old queues stay reserved. Reject extra
BARs, controller memory buffers and persistent memory regions. Their control
registers could otherwise give the driver access to another decoder.

The [capability walk](../q35/msix.c) follows each next pointer within the
256-byte PCI header and capability area. Unknown, overlapping, truncated
or repeated capabilities fail. INTx must be masked and MSI and MSI-X off.
MSI-X can direct interrupts to addresses chosen in its table. Even a few
bytes of that table on a register page would give the driver control of
them. Check both BAR indicators, all 16 bytes per vector and one 64-bit
pending word per group of up to 64 vectors. Require both ranges inside
BAR0 and wholly outside the two pages granted. They can share a private
page but cannot overlap each other.

The controller must support NVM commands, eight queue entries, 4 KiB pages
and adjacent 32-bit doorbells. The startup probe uses four entries.
[Both clients](../nvme_regs.h) check the same capability fields. On each
binding and shutdown the HAL rechecks the PCI function, BAR, command,
interrupt layout and controller capabilities before accessing the queues.

The [temporary CPU mappings](../x86_64/window.c) share compatible upper
tables with the kernel. Each grant adds two supervisor BAR pages and one
separate remapping-unit page. A list records exactly the slots added so a
conflict or retirement can undo them in reverse order. Seven page tables
and ten slots cover three four-level walks sharing the first root entry.
The driver also sees the two register frames at `40200000` and `40201000`
in hex. The [user layout](../../driver/docs/README.md) stays fixed while
the physical addresses can move. No mapping includes the MSI-X pages.

[vtd.c](../vtd.c) checks for an active unit, empty root and clear fault state.
It clears five reserved image pages, each 4 KiB. Only READ receives all
five. Both identification fixtures use the admin pair and the answer
page. The other two slots stay absent from the CPU and device maps.
READ also receives five CPU-only report pages starting at `40207000`.
They carry the request and copies of the header, requested sector and
16 KiB entry array. Identify needs just the first page. None of the
report frames can appear in a DMA slot. The HAL returns physical
addresses for the kernel to map. The device
sees a different address space. The startup probe and driver share
[register offsets and queue requirements](../nvme_regs.h).

| Device address | Use | Device access |
| --- | --- | --- |
| 0x20000000 | Admin submissions | Read |
| 0x20001000 | Admin completions | Write |
| 0x20002000 | I/O submissions | Read |
| 0x20003000 | I/O completions | Write |
| 0x20004000 | Read result | Write |

Only the [verified requester](dma.md#two-sets-of-page-tables) can walk these tables. The HAL publishes the new tables, waits
for global context and IOTLB invalidations and checks VT-d before enabling
bus mastering. The driver programs queues and commands. These permissions
limit RAM access. The driver has authority over the controller's storage.

## Take the binding back

After the driver leaves the CPU, the HAL writes zero to CC and waits for
Ready to fall. On this QEMU model the disable transition drains the namespaces
and removes the queues. The HAL clears bus mastering and reads it back, then
clears and verifies the queue addresses and sizes. It detaches the requester,
removes the active translations, publishes the changes and checks completion of
both global invalidations with read and write draining. Only then can it
erase the pages. They stay reserved in the image. An unsafe teardown stops
the machine.

[The QMP check](../../tools/check_driver_dma.py) pauses the fault fixture in
ring 3. It walks the CPU and device page tables independently, matches
the physical pages and checks the permissions. On the first run the host
queues BREAK while the binding is live. The next timer tick stops the
driver. The monitor reports vector 80 without an exit code and refuses
`CONT`. On a second run the driver reaches the absent I/O queue and
faults at `40204000`. For READ, QEMU slows the disposable disk so the host can
pause the driver and check both additional I/O queue pages. The guest
runs the same image and the host compares every byte of the sector.
After every return the host checks the PCI command
and MSI-X state, controller status, queue registers, active root,
invalidations and pending faults. These
observations cannot establish when a physical device finishes a delayed
transfer.
