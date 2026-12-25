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
| `STATUS` | Show frame counts, stack budget, COM1 interrupt count, NVMe state, boot source and physical scratch range and free buffer RAM. |
| `REGS` | Sample CS, RSP and control registers in the running monitor. |
| `MAP` | Print the GPT disk GUID in disk byte order, device and file paths, and the final EFI region map. |
| `CREATE name size` | Reserve an empty buffer. Use decimal bytes, `K` for KiB or `M` for MiB. |
| `BUFFERS` | List names, readable lengths, capacities and states, then show free space in the pool. |
| `PUT name hexbytes` | Finish an empty buffer with a single string of hex pairs. Use `-` for a complete zero-byte result. |
| `LOAD name [FRAMES]` | Receive a [binary artifact](serial-protocol.md#binary-frame) from COM1 in an empty buffer. |
| `SAVE name [FRAMES]` | Export exactly the produced bytes of a complete buffer. |
| `DUMP name [FRAMES]` | Extract incomplete bytes for diagnosis. The buffer remains incomplete. |
| `PEEK name offset` | Read one byte at a hexadecimal offset from the start of the buffer. |
| `DROP name` | Erase and release a buffer with no active user. |
| `POKE address byte`, `PEEK address` | Change or read one byte in the monitor's 4 KiB scratch page. Both arguments are hexadecimal. All other addresses are refused before access. |

For example, if `STATUS` reports `Physical scratch 12F000-12FFFF`, enter
`POKE 12F000 2A` and then `PEEK 12F000`. The address can change between builds.
Scratch is volatile. BREAK at the prompt discards a partial command.
`RUN` reports the missing process isolation and preemption. Supervised execution
and general memory access remain future work.

With `make display`, look at `.build/live.png` after each prompt. The
[framebuffer console](../display/docs/README.md) shows the accepted command
line in mint and the reply in white. It draws the edited line on submission.
Raw stream writes bypass the display.

## Try a named buffer

The same inventory is available on COM1 and the guest keyboard. Try these
commands on a fresh boot. The star is the prompt.

```text
*CREATE SOURCE 64K
OK
*CREATE OBJECT 1M
OK
*PUT SOURCE 42494C4C59
OK
*BUFFERS
NAME                LENGTH  CAPACITY  STATE
SOURCE                   5     65536  COMPLETE
OBJECT                   0   1048576  EMPTY
Buffer RAM 983040 / 2097152 bytes free in image (4 KiB pages)
*PEEK SOURCE 4
SOURCE +4  59
*PEEK SOURCE 5
Outside buffer length
*DROP SOURCE
OK
```

The five bytes spell `BILLY`. The Y is at offset 4 because the first
byte is at offset 0. Even with 65,536 bytes reserved, the sixth byte
has no value to read. Physical `POKE` still reaches only scratch.

This build holds up to 16 names in a 2 MiB pool. Each name begins with
an ASCII letter and can contain up to 16 letters, digits, dots, underscores
and hyphens in total. Case does not matter. Every positive capacity takes
whole 4 KiB pages, including a final partial page. `BUFFERS` reports the
exact capacity and charges the rounded reservation to free space.

`PUT` is a single-line way to make test data. The 79-character command
limit includes the verb, name and spaces. A malformed or oversized
value leaves the buffer empty. To replace completed data, choose a new
name or explicitly drop and recreate the old one. Reset loses the entire
inventory. [Follow the reservation in C](docs/README.md#follow-a-named-buffer).

## Transfer host files

Run `make run`, `make display` or `make keyboard` in MD-Core. Type these
commands **in the host terminal**, waiting for the star after each one.

```text
CREATE IMAGE 128K
:load IMAGE .build/monitor.efi
PEEK IMAGE 0
PEEK IMAGE 1
:save IMAGE .build/returned.efi
```

The first two bytes are `4D` and `5A`, ASCII M and Z. In another shell,
run `cmp .build/monitor.efi .build/returned.efi` before rebuilding.
A successful comparison prints nothing. Choose a fresh output filename
each time. The host refuses to overwrite an existing file.

The colon belongs to the host. It opens the path and sends only the
verb, buffer name and optional `FRAMES` over COM1. Quote paths with spaces.
The [file client](../tools/artifacts.py) uses one ordinary frame for
uploads up to 4 KiB and [numbered records](serial-protocol.md#multiple-frames)
for longer uploads and all file exports. Guest keyboard commands can
inspect the result. File paths stay on the host.

In `make keyboard`, type `:break` in the terminal during a long transfer
to interrupt it at a record boundary. Check `BUFFERS`. To extract
an incomplete result, use `:dump IMAGE .build/partial`. The host writes
`.build/partial.incomplete`. Both `SAVE` on that buffer and `:load` on a
file with this suffix are refused. A failed export leaves the original
available to try again. A failed upload needs a new empty reservation.

Run `make artifacts` for the [automated exercise](../tools/docs/README.md#how-to-check-file-transfers).
Add `Q35_ARGS=--keyboard` to inspect `BOOT` (the boot image), `ALL`
(every byte value) and `CUT` (one good record before BREAK) in that guest.

## Try BREAK during an upload

Run `make recovery` for the full [Q35 demonstration](../tools/check_recovery.py).
The host starts a ten-byte upload, sees `BILLY` in guest RAM, then sends
BREAK. It tries to drop the buffer and write to scratch before allowing
the guest back to the prompt. Inspect `.build/interrupted.png` and
`.build/recovery.png`. The surviving five bytes belong to `CUT`.
All ten bytes of `CHECKSUM` arrived, but its checksum failed.

Use `make recovery Q35_ARGS=--keyboard` to open the keyboard window on
that same guest after the checks. All seven reservations remain available.
Try `PEEK CUT 4`, `PEEK CUT 5` and `PEEK ALL FF`.

To interrupt a transfer yourself in `make run` or `make display`, enter
`CREATE CUT 10` and `LOAD CUT`. At `READY LOAD` press Return when the
host asks. The text runner sends BREAK before sending any payload.
Try `BUFFERS`. Expect length 0 and state `INCOMPLETE`. Use a new
reservation for a retry, or explicitly drop and recreate this one.

In `make keyboard`, enter both commands in the **terminal**, then type
`:break` there after `READY LOAD`. Keyboard-only `LOAD` is refused.
During a transfer the receiver owns COM1, cancels the keyboard draft
and ignores typing in the guest window. The [receiver](docs/README.md#interrupt-an-upload)
returns control to the editors after verification or a fresh connection.
A pause alone never restores the prompt.

## Use the keyboard

Run `make keyboard` for a live [guest window](../tools/docs/README.md#how-to-try-the-keyboard).
The Stage 0 guest listens on the first PS/2 port of the emulated Q35
i8042 when a display is mapped. Use the US layout, letters, number row,
punctuation, Shift, Space, Backspace, Delete and Return or keypad Enter.
Backspace and Delete both remove the last character. The cursor stays at
the end. Arrow navigation, history, shortcuts and USB keyboards are outside
this implementation.

Try typing `TES` in the window. Leave it there and run `STATUS` in the
terminal. Your three letters reappear at the new prompt. Finish with
`T FAIL` and Return in the window. The expected short-write error proves
the original draft survived. Each input has its own 79-character limit.
Sending `:break` in the terminal cancels both drafts. Neither `:break`
nor `:quit` is a guest command.

## Who can enter

The temporary Stage 0 image boots armed. An installed developer build requires explicit selection at boot. While armed, control of the designated developer console gives the operator full access. Keep the HAL in sole control of the UART and its interrupt. An ordinary console client receives byte operations only.

An authorized DOS debugger can request entry through a specific live monitor-entry grant. The microkernel checks the grant and the boot choice. An ordinary shell, diagnostic tool or process started by `RUN` gains no implicit entry right. The request brings control to the developer console. It cannot submit privileged command text. Physical BREAK remains available independently.

Consumer images omit the monitor, its commands and all entry paths, including the panic path.
