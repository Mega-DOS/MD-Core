# Microkernel

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

The microkernel manages execution, address spaces and grants. The [HAL](../hal/README.md) supplies the hardware operations needed to enforce them. The [machine monitor](../monitor/README.md) is the microkernel’s developer interface. The first interactive test runs over COM1.

## Private object kinds

[object_kind.h](object_kind.h) assigns zero to an invalid kind and one to a monitor buffer. Add kinds as the kernel needs to distinguish them.

Keep these numbers inside the kernel. A buffer name selects storage for the operator. A launched program receives a stream grant. The grant supplies authority and its launch role identifies input, output or diagnostics. The Executive uses uniform type identifiers for object types. None of these interfaces expose the private enum.
