# Can the disk controller still write that page?

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

[Context map](../../CONTEXT-MAP.md) · [Startup order](../../microkernel/docs/README.md) · [Repeat the test](../../tools/docs/README.md#how-to-check-dma-isolation)

Run `make dma` on the [disposable Q35 machine](../../README.md#run-the-monitor).
Look for the **same address** on the second and fourth lines of this part
of `STATUS`. The addresses are hexadecimal and can move between builds.

```text
VT-d root 13F000  requester 8  RAM mappings cleared
Identify MD0001  allowed write 119000
Outside buffer 11A000  fault 80FFFF0500000008  4 KiB intact
After revoke   119000  fault 80FFFF0500000008  4 KiB intact
```

The controller wrote its own identity to `119000`. Later it tried to
write the very same answer to the very same address. This time the
hardware refused it. The monitor shows saved evidence from startup.
You can ask for `STATUS` repeatedly without starting the disk.

A missing or incomplete Identify reply gives `DMA allowed write`. A
complete reply that contradicts the PCI vendor gives
`NVMe controller identity`. The [host fixtures](../tests/test_identity.c)
distinguish the two before the guest can reuse the answer page.

## Two sets of page tables

A CPU instruction that writes memory goes through the CPU's page tables.
An NVMe controller can write memory on its own. That's **direct memory
access** (DMA). Intel's VT-d hardware is an I/O memory management unit
(IOMMU) that checks device addresses against a different set of tables.
The CPU root is `CR3`. The device root is the address after `VT-d root`.

Start at [kernel_entry](../../microkernel/start.c). UEFI boot services
have ended. The processor can still use OVMF's address mappings to reach
the controller. [contain_devices](../q35.c) checks the single root bus,
stops the inherited controller and clears bus mastering. This stops new
device-initiated transfers on this fixture. The old queues stay reserved.
The HAL refuses unknown devices before starting its own probe. The
supported topology has the Q35 host bridge in slot 0 and the chipset
functions in slot 31, including an empty SATA controller. Slots 1 through
30 accept one NVMe controller and optionally one standard VGA device,
each at function zero. The [boot path](../../boot/docs/README.md#which-controller-did-firmware-use)
must match the sole NVMe endpoint. Bridges, multiple segments, additional
functions and hotplug are outside the fixture. On [this QEMU controller](https://github.com/qemu/qemu/blob/v10.0.12/hw/nvme/ctrl.c#L7149-L7210),
disabling the controller drains namespaces and retires its queues.
Require CC, RDY and CFS clear and read back the cleared PCI bus-master bit.

## Which unit checks this requester?

The firmware describes a possible route. The first live check happens
before the HAL allows the controller to use it.

1. [Board discovery](../q35/discovery.c) verifies the XSDT children in
   retained RAM using [bounded field reads](../q35/acpi.h) and saves the
   extent of a single ACPI DMA remapping table (DMAR). After PCI
   enumeration the [scope walk](../q35/dmar.c)
   checks [hardware unit definitions](https://cdrdv2-public.intel.com/671081/vt-directed-io-spec.pdf#page=157)
   (DRHD) against the functions present on segment zero, bus zero. An
   explicit endpoint wins. A final
   include-all unit can cover an otherwise unmatched requester. QEMU's
   separate I/O APIC scope cannot authorize a disk. Duplicate or missing
   coverage, bridges and reserved memory requests (RMRR) stop the boot.
   This port cannot safely preserve a device's identity mapping to RAM.
2. Before restoring NVMe decode, [check the whole page](../q35/bar.c)
   of every unit, including any assigned to other functions. A second
   unit claiming the controller's BAR would make that address ambiguous.
   This profile supports aligned register pages in the upper half of the
   32-bit address space below the MSI window. Exclude ECAM, PCI decoders,
   both discovered APICs and the Q35 chipset reservation through LPC.
   Both tested machines supplied `FED90000`. A host fixture moves the page
   to `D1234000`, outside the I/O APIC's page table.
3. [Read the capabilities](../q35/vtd_layout.c) on a version 1.0 unit.
   The fault record offset in CAP and the invalidation offset in ECAP
   count 16-byte blocks. The IOTLB command occupies the second eight
   bytes of its block. Both blocks must fit the page and avoid each
   other and the fixed registers. The measured `STATUS` line is
   `VT-d unit FED90000  IOTLB F8  fault 220`. All three values are hex.
4. [Start translation](../vtd.c) with a clear status, no inherited root,
   no busy commands, masked faults and no pending record. Require legacy
   three-level walks, one fault slot and read and write drains. This
   fixture uses noncoherent walks, so the HAL writes back each table
   and fences the batch before invalidation. It leaves queued
   invalidation, pass-through and interrupt remapping off. The same
   unit serves startup, [driver grants](driver-dma.md), faults, retirement
   and `GO`. Only the supervisor can map the unit.

Follow [vtd_start](../vtd.c). Its root table selects a bus. Each bus can have a context
table that selects a device and function. The default PCI address `00:01.0`
means bus zero, slot one, function zero. The [requester ID](../GLOSSARY.md)
is `(bus << 8) | (slot << 3) | function`, which gives **8** by default.
In slot 3 this becomes hexadecimal `18`. Only the observed requester gets
a context. It selects domain 1 and a three-level page table.

Each table starts empty. The HAL gives a device address the same numeric
value as its physical address, so disabling translation would expose the
test pages directly. Only three final entries have any rights. Read the
directions from the controller's point of view.

| Page in the sample | Device rights | Purpose |
| --- | --- | --- |
| `117000` | Read | Fetch a command from the submission queue. |
| `118000` | Write | Put a result in the completion queue. |
| `119000` | Write, then none | Receive the controller identity once. |
| `11A000` | None | Detect a write outside the authorized buffer. |

The four consecutive pages and six translation table pages occupy **40 KiB**
inside the image. The two leaf tables cover a possible crossing of a 2 MiB
boundary. The monitor's named buffers and physical scratch page are separate.
The HAL waits for the unit to acknowledge the root, invalidate cached
translations and enable translation before it allows bus mastering.

## Three commands and two faults

In [identify](../nvme_probe.c), the CPU fills a 64-byte admin command.
Opcode 6 and selector 1 ask the controller to [identify itself](https://github.com/qemu/qemu/blob/v10.0.12/hw/nvme/ctrl.c#L5317-L5322).
The first data pointer names a 4 KiB page. After a memory fence the CPU
writes the new queue tail to the **doorbell**, a register at offset
`0x1000` from the controller base. The controller fetches the command,
attempts the transfer and writes a 16-byte completion. The HAL polls for
its phase bit, command ID and queue position with a bounded wait.

1. **Allow.** Fill the answer page with `A5`. Require a successful
   completion, no fault and a [controller reply](../q35/identity.h)
   matching the live PCI vendor. The serial, model and firmware fields
   must all contain printable data. Copy all 72 identity bytes, including
   serial padding, for comparison with the later driver reply.
2. **Deny.** Target the next page, filled with `A5`. Require the matching
   write fault and all 4,096 bytes unchanged. Save the fault and acknowledge
   it so the next attempt must produce fresh evidence.
3. **Revoke and retry.** With no command outstanding, clear the answer's
   write permission. The IOMMU caches translations in its IOTLB. Publish
   the changed table and request [global invalidation](https://github.com/qemu/qemu/blob/v10.0.12/hw/i386/intel_iommu.c#L2568-L2605)
   with read and write draining. Wait for completion and check the scope.
   Fill the still-reserved page with `5A` so a second identical answer would
   be visible. Retry the first destination. Require a new matching fault
   and all 4,096 marker bytes intact.

On QEMU 10.0.12 all three commands returned status zero. Check the
[remapper's permission check](https://github.com/qemu/qemu/blob/v10.0.12/hw/i386/intel_iommu.c#L1125-L1134)
and [fault recording](https://github.com/qemu/qemu/blob/v10.0.12/hw/i386/intel_iommu.c#L577-L594)
to see why we inspect both the fault and the destination. The low half
of each fault record holds the page address. Decode the high half
`80FFFF0500000008` from the sample like this.

| Bits in the high half | Meaning here |
| --- | --- |
| 63 and 62 | A valid record for a write. |
| 39 through 32 | Reason `05`, missing write permission. |
| 31 | Clear. No process address space ID accompanies the request. |
| 15 through 0 | Requester `0008`, the same NVMe function. |

## What survives the test

The HAL [stops NVMe again](https://github.com/qemu/qemu/blob/v10.0.12/hw/nvme/ctrl.c#L7149-L7210),
clears bus mastering, removes the queue mappings and disconnects the
requester. It invalidates cached contexts and translations, checks both
markers again and leaves translation **on with an empty root**. The
controller and VT-d registers disappear from the CPU map when CR3 changes.
The probe pages stay reserved for inspection. If any check fails, the
guest stops and resets before the prompt. It never offers suspect pages
to another owner. `RUN` still requires process isolation and preemption.

This is a boot-time check of the [reference machine's DMA rule](https://github.com/Mega-DOS/MD-Design/blob/main/docs/specs/02-reference-machine.md#m5--devices-and-dma).
The trusted firmware interval precedes it. The HAL assumes the pinned
chipset layout and a single NVMe function with no downstream bridge,
hotplug, peer device traffic or endpoint translation cache. Device
interrupts stay masked. This test covers polled admin commands only.
The [ring 3 driver](driver-dma.md) gets a fresh binding after this check.
Interrupt remapping, concurrent requests, physical hardware and real-device
drain behavior require separate evidence.
