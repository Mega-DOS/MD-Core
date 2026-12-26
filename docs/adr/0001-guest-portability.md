# Compile common guest code for both CPU targets

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

Stage 0 must work on Q35 while we bring up another machine. A native
instruction in a shared header can silently tie every caller to the
first CPU. Build each common C unit as real x86-64 and AArch64 COFF
objects and check the machine field in each. Keep a [reviewable
inventory](../../tools/guest_sources.py) of the remaining assumptions.
Fail when a unit is unclassified or a classification goes stale.

Follow the [port contract](https://github.com/Mega-DOS/MD-Design/blob/5451a303d4868f66b2612000a5c56ba2c9e86317/docs/specs/13-kernel-and-ports.md#what-a-port-owns).
A CPU owns its ABI, instruction sequences, entry frames, translations
and ordering. A board owns discovery, ranges, interrupt routing, DMA
containment and reset. UEFI adaptation owns firmware calls and boot
evidence. Device protocol code owns formats and queue operations.
Common algorithms and Process policy consume these contracts. Build,
emulator and test tools execute on the host.

The [host check](../../tools/docs/README.md#check-guest-portability)
protects the compilation boundary. A hard-coded AMD64 image filter
can compile on Arm too. Review the meaning of constants, layouts and
included headers separately. Keep stack proofs and live machine tests
as independent requirements.
