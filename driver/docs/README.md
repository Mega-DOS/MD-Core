# Follow a command from ring 3 to the NVMe controller

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

See the [storage terms](../GLOSSARY.md) and [publication rules](../../docs/adr/0002-boot-disk.md).

Run `TEST NVME` on the default disposable Q35 guest. It should report
serial MD0001 and namespace 1 should contain 135168 blocks of 512 bytes.
Run `TEST DRIVERFAULT` and expect a fault at 40204000. Try `TEST NVME`
again. A second identification exercises a fresh launch after the fault.

Start at [nvme_main](../nvme.c). The kernel enters user mode with a private
x64 stack, no arguments and one request in [nvme_report](../nvme.h).
These hexadecimal addresses refer to two separate views of the same pages.

| CPU virtual address | NVMe address | Purpose |
| --- | --- | --- |
| 40200000–40201FFF | | Controller registers and queue doorbells |
| 40202000 | 20000000 | Administrative submissions |
| 40203000 | 20001000 | Administrative completions |
| 40204000 | 20002000 | I/O submissions |
| 40205000 | 20003000 | I/O completions |
| 40206000 | 20004000 | Device answer |
| 40207000 | | Private request and result |
| 40208000–4020BFFF | | Extra private report space for READ |

The I/O queue pair is present only during a block read. Both identification
tests leave those two slots empty in both address spaces. All report pages
are private to the CPU.

The kernel and HAL have already stopped firmware access and restricted
the controller's DMA. The driver programs fresh queue addresses. Each
doorbell is a register that tells the controller how far the CPU has
advanced in one queue. The CPU fills a command before ringing its doorbell
and waits for the controller to change the phase bit in the completion.
The controller can now overwrite its answer on the next command, so copy
the complete controller identity before selecting the firmware
namespace. Identify Active Namespace List must return that ID when
starting immediately before it. [Identify Namespace](../namespace.h)
then supplies capacity, EUI-64 and the active block format. Only
512-byte blocks without metadata or protection information are supported.
Driver exit code 6 means the selected namespace could not be identified.
Code 7 means unsupported format or inconsistent capacity. A read refused
after retirement names the conflicting field and the first differing byte
in the saved and observed evidence. Byte offsets start at zero. A corrupt
primary table yields `invalid primary GPT` without exposing sector data.

Mode 0 requests identification and normal shutdown. Mode 1 identifies
the namespace, pauses briefly for the host to inspect the mapping and
tries to read the absent I/O submission page. The expected page fault takes control
away from the driver while the device is enabled. On an
ordinary exit, `int 0x80` enters the kernel with the result in RAX, zero
for success. In either case the HAL must independently stop the controller
before reclaiming the pages. A timeout alone gives no such assurance.

## What belongs in user support

The [driver](../nvme.c) owns command construction, phase checks and queue
indices. The [three user operations](../support.h) give it no new grants.
Only the HAL can change mappings, route interrupts, switch privilege or
[retire DMA](../../hal/docs/driver-dma.md). After a driver BREAK the
[guest check](../../tools/check_storage.py) runs an ordinary upload. Reading
the former register window at `40200000` must fault before a fresh Identify.

- `driver_order` orders earlier reads and writes before later ones. Publish
  a filled submission before the doorbell. Observe the completion phase
  before consuming its fields and data. This requires DMA-coherent queue
  and answer pages, with the controller mapped as device memory. A barrier
  cannot replace cache maintenance on a noncoherent board.
- `driver_relax` hints that a bounded poll is spinning. It grants no ordering
  and does not sleep or extend a timeout.
- `driver_exit` transfers the full status to the native exit gate. It never
  returns to user code.

[Q35 support](../x86_64/support.c) uses MFENCE, PAUSE and INT 80h with
uncached device registers and coherent RAM. The separately linked driver
and its calls share the 4 KiB stack bound. [Arm support](../aarch64/support.c)
emits DMB SY and YIELD. Its SVC 0 with X0 status and X8 zero is a
compile-only probe of the [earlier call proposal](https://github.com/Mega-DOS/MD-Design/blob/5451a303d4868f66b2612000a5c56ba2c9e86317/docs/specs/04-execution-abi.md#earlier-aarch64-proposal).
An Arm user ABI, Device register attributes, coherent Normal memory,
live ordering, SMMU grants and safe retirement all need real guest tests.

Run `make portable` for the [COFF checks](../../tools/driver_objects.py).
Run `make native dma` for protected Q35 execution and confinement.

## Read a block

Try `READ 1`. Its first eight bytes spell EFI PART in ASCII
(`4546492050415254`). Try `READ 2048` for the start of the EFI partition.
`READ 135168` should report a range error because counting begins at zero.

Mode 2 checks the requested address before creating I/O queues.
An out-of-range request returns 2 after a clean shutdown with no media
reads. Queue zero handles administration. Queue one accepts six Read
commands. The first fetches the primary GPT header. Its
[checked geometry](../gpt.h) selects the entry array. Four reads of
eight blocks each fill the same 4 KiB DMA page in turn. The driver
copies each chunk into its private report before asking for the next.
The final command reads the operator's sector.

After retirement the [monitor](../../monitor/disk.c) compares the entire
72-byte controller identity, namespace, EUI, block count and primary
header against independent startup evidence. It checks the header and
array CRCs, then selects the firmware partition number using the entry
stride. Occupied partitions must have unique identities and disjoint
ranges. The selected ESP must match the boot GUID and extent.

This reader supports revision 1.0 headers of 92 bytes and a 16 KiB
entry array. The fixed bound keeps one transaction within the private
report and queue depth. There is no GPT repair, authentication or
write support. See [the live disk substitution](../../tools/docs/README.md#how-to-check-native-reads).
