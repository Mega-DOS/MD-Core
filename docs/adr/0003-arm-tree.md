# Retain board ranges across ArmVirt firmware exit

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

ArmVirt supplies a [device tree](../../hal/GLOSSARY.md) in memory
owned by firmware. The board needs its description of installed memory
and the output UART after the firmware allocation can expire.

Validate the allocation against the first UEFI map. Decode the tree
into numeric spans inside the retained image, then discard its pointer.
Validate console ownership against every candidate final map. This
lets the native entry diagnose a bad handoff version using a console
whose binding is independent of the rejected record. Never issue
firmware calls from native code.

The [page ledger](../../microkernel/GLOSSARY.md) charges board
reservations once, even across several firmware owners. Descriptors
still have to account for the rest of each bank. Device ranges only
allow the ledger to recognize external firmware descriptors. They
grant no right to access those devices.

See the [Arm walkthrough](../../boot/docs/README.md#armvirt-serial-checkpoint)
and the [port contract](https://github.com/Mega-DOS/MD-Design/blob/5451a303d4868f66b2612000a5c56ba2c9e86317/docs/specs/13-kernel-and-ports.md#what-a-port-owns).
