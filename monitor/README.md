# Machine monitor

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

This is the [microkernel’s](../microkernel/README.md) privileged developer interface. The separate source directory lets consumer builds omit the monitor and its entry paths.

Read the [serial protocol](serial-protocol.md) for command mode, transfer framing, diagnostic extraction and recovery after BREAK. The [glossary](GLOSSARY.md) defines the operating terms. The [monitor design](https://github.com/Mega-DOS/MD-Design/blob/main/docs/specs/07-microkernel-and-hal.md#machine-monitor) covers entry, isolation and resource ownership.

[Trace a command from input to reply](docs/README.md) or return to the [context map](../CONTEXT-MAP.md).

## At the prompt

[Boot the disposable disk](../README.md#run-the-monitor). After firmware I/O
ends, the [HAL](../hal/README.md) prints the monitor's output over COM1.
Commands accept up to 79 printable ASCII characters. Letter case does not
matter. Backspace and DEL remove a character. CR LF, CR and LF end a line.
An overlong line or an invalid byte invalidates the entire command.

| Command | What to expect |
| --- | --- |
| `HELP` | List available operations. |
| `TEST FAIL` | Write two bytes into a one-byte stream, report the expected failure and return to the prompt. |
| `STATUS` | Show frame counts, stack budget, COM1 interrupt count, NVMe state, boot source and physical scratch range. |
| `REGS` | Sample CS, RSP and control registers in the running monitor. |
| `MAP` | Print the GPT disk GUID in disk byte order, device and file paths, and the final EFI region map. |
| `POKE address byte`, `PEEK address` | Change or read one byte in the monitor's 4 KiB scratch page. Both arguments are hexadecimal. All other addresses are refused before access. |

For example, if `STATUS` reports `Physical scratch 12F000-12FFFF`, enter
`POKE 12F000 2A` and then `PEEK 12F000`. The address can change between builds.
Scratch is volatile. BREAK at the prompt discards a partial command.
`RUN` reports the missing process isolation and preemption. Supervised execution,
general memory access and artifact transfers remain future work.

With `make display`, look at `.build/live.png` after each prompt. The
[framebuffer console](../display/docs/README.md) shows the accepted command
line in mint and the reply in white. It draws the edited line on submission.
Raw stream writes bypass the display. Input still comes from COM1.
[Local keyboard input](https://github.com/Mega-DOS/MD-Core/issues/2) follows separately.

## Who can enter

The temporary Stage 0 image boots armed. An installed developer build requires explicit selection at boot. While armed, control of the designated developer console gives the operator full access. Keep the HAL in sole control of the UART and its interrupt. An ordinary console client receives byte operations only.

An authorized DOS debugger can request entry through a specific live monitor-entry grant. The microkernel checks the grant and the boot choice. An ordinary shell, diagnostic tool or process started by `RUN` gains no implicit entry right. The request brings control to the developer console. It cannot submit privileged command text. Physical BREAK remains available independently.

Consumer images omit the monitor, its commands and all entry paths, including the panic path.
