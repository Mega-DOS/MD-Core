# A temporary NVMe binding on Q35

*Mega-DOS contributors and OpenAI Codex.*

The [startup proof](dma.md) leaves translation enabled and the VT-d root empty.
The HAL retains that root, the matched PCI requester and the physical address of
BAR0. Each driver run starts with a stopped controller. The fixture has one
CPU, one requester with a binding and no device translation caches.

## Bind before dispatch

The kernel supplies temporary supervisor access to the VT-d register page and
the first two pages of BAR0. [q35.c](../q35.c) checks the saved address against
PCI configuration, requires memory decoding with mastering off and blocks INTx.
The driver polls. MSI-X must be disabled. Its table and pending bits live at
offsets 0x2000 and 0x3000, outside both register pages.

[vtd.c](../vtd.c) checks for an active unit, empty root and clear fault state.
It clears five reserved image pages, each 4 KiB. Only READ receives all
five. Both identification fixtures use the admin pair and the answer
page. The other two slots stay absent from the CPU and device maps.
The HAL returns physical addresses for the kernel to map. The device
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
faults at `40204000`. After every return the host checks the PCI command
and MSI-X state, controller status, queue registers, active root,
invalidations and pending faults. These
observations cannot establish when a physical device finishes a delayed
transfer.
