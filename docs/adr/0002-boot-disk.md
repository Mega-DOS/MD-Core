# Check boot identity after driver retirement

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

A [namespace](../../driver/GLOSSARY.md) number is local to a controller.
A replacement backing disk can keep both the number and the serial.
UEFI records the boot path, whole-disk capacity and primary GPT header.
The board binds that path to the PCI requester and saves the identity
from the successful DMA probe. The confined driver identifies both
controller and namespace again and reads the primary table with the
requested sector.

Keep the report in five private CPU pages for a 16 KiB entry array,
the primary header, identity and result. The controller gets one reusable
answer page. Process releases a result only after the HAL has stopped
the controller and withdrawn its grants. The monitor then uses the
[GPT validator](../../driver/gpt.c) and compares the selected partition,
header and hardware evidence before returning any sector.

This costs 33 extra sectors per request. It detects inconsistent evidence.
It cannot authenticate a disk that reproduces the same identifiers and
table. See [the independent read](https://github.com/Mega-DOS/MD-Design/blob/5451a303d4868f66b2612000a5c56ba2c9e86317/docs/specs/07-microkernel-and-hal.md#k2--from-handoff-to-the-first-independent-read).
