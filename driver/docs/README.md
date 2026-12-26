# Follow a command from ring 3 to the NVMe controller

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

Run `TEST NVME` on the disposable Q35 guest. The controller should report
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

The I/O queue pair is present only during a block read. Both identification
tests leave those two slots empty in both address spaces. The report page
is private to the CPU in every mode.

The kernel and HAL have already stopped firmware access and restricted
the controller's DMA. The driver programs fresh queue addresses. Each
doorbell is a register that tells the controller how far the CPU has
advanced in one queue. The CPU fills a command before ringing its doorbell
and waits for the controller to change the phase bit in the completion.
The controller can now overwrite its answer on the next command, so copy
the serial before asking about namespace 1.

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

Mode 2 checks the requested address against the namespace size before
creating I/O queues. Queue zero accepts administrative commands such as
Identify. Queue one accepts only the driver's three Read commands here.
The driver creates the completion queue first so that the submission
queue has a destination for replies. It polls both with interrupts masked.

Each Read fills the same answer page. The driver copies block 1 (primary
GPT header), block 2 (first partition entries) and the requested block
into separate fields before returning. The kernel can check the fixture
identity before showing the result. The host compares all 512 bytes of
several reads with the original [disk](../../tools/check_storage.py).
The driver returns 2 for an out-of-range block after a clean shutdown.

The [identity check](../../monitor/disk.c) compares the firmware path,
controller serial, namespace ID and EUI bytes, disk and ESP GUIDs, block
size and partition extent before displaying bytes. The EUI is zero on
this fixture and cannot identify a disk by itself. Only this fixed GPT
layout is supported. This check provides no general GPT repair, integrity
validation or write authorization. See [the live disk substitution](../../tools/docs/README.md#how-to-check-native-reads).
