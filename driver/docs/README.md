# Follow a command from ring 3 to the NVMe controller

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

Run `TEST NVME` on the disposable Q35 guest. The controller should report
serial MD0001 and namespace 1 should contain 135168 blocks of 512 bytes.
Run `TEST DRIVERFAULT` and expect a fault at 40208000. Try `TEST NVME`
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

The kernel and HAL have already stopped firmware access and restricted
the controller's DMA. The driver programs fresh queue addresses. Each
doorbell is a register that tells the controller how far the CPU has
advanced in one queue. The CPU fills a command before ringing its doorbell
and waits for the controller to change the phase bit in the completion.
The controller can now overwrite its answer on the next command, so copy
the serial before asking about namespace 1.

Mode 0 requests identification and normal shutdown. Mode 1 attempts a
read of the unmapped page after the report after startup. The expected page fault
takes control away from the driver while the device is enabled. On an
ordinary exit, `int 0x80` enters the kernel with the result in RAX, zero
for success. In either case the HAL must independently stop the controller
before reclaiming the pages. A timeout alone gives no such assurance.
