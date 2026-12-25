# Machine monitor

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

This is the [microkernel’s](../microkernel/README.md) privileged developer interface. The separate source directory lets consumer builds omit the monitor and its entry paths.

Read the [serial protocol](serial-protocol.md) for command mode, transfer framing, diagnostic extraction and recovery after BREAK. The [glossary](GLOSSARY.md) defines the operating terms. The [monitor design](https://github.com/Mega-DOS/MD-Design/blob/main/docs/specs/07-microkernel-and-hal.md#machine-monitor) covers entry, isolation and resource ownership.

## First working build

The first test starts after firmware I/O ends. Use the [HAL](../hal/README.md) to print the native banner and `*` over COM1, answer `HELP`, report a failed test and accept the next command. No disk or shell is required.

Next, send monitor text to both serial and a local display. Keep binary artifact transfers on the serial stream alone. Reuse the same freestanding text renderer in the later console service. Local keyboard input follows separately.

## Who can enter

The temporary Stage 0 image boots armed. An installed developer build requires explicit selection at boot. While armed, control of the designated developer console gives the operator full access. Keep the HAL in sole control of the UART and its interrupt. An ordinary console client receives byte operations only.

An authorized DOS debugger can request entry through a specific live monitor-entry grant. The microkernel checks the grant and the boot choice. An ordinary shell, diagnostic tool or process started by `RUN` gains no implicit entry right. The request brings control to the developer console. It cannot submit privileged command text. Physical BREAK remains available independently.

Consumer images omit the monitor, its commands and all entry paths, including the panic path.
