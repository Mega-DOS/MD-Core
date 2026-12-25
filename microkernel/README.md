# Microkernel

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

The Stage 0 microkernel checks the boot record, accounts for memory and calls the [HAL](../hal/README.md) to prepare the machine. It then enters the [machine monitor](../monitor/README.md) over COM1. [process.c](process.c) manages a [single isolated process](../hal/docs/user.md) at a time.

[Read the startup checklist](docs/README.md) to see what the kernel does before the first prompt. The [context map](../CONTEXT-MAP.md) connects it to the loader and HAL.

## Private object kinds

[object_kind.h](object_kind.h) assigns zero to an invalid kind and one to a monitor buffer. Add kinds as the kernel needs to distinguish them.

Keep these numbers inside the kernel. A buffer name selects storage for the operator. A launched program receives a stream grant. The grant supplies authority and its launch role identifies input, output or diagnostics. The Executive uses uniform type identifiers for object types. None of these interfaces expose the private enum.
