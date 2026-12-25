# Follow HELP through the monitor

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

[Context map](../../CONTEXT-MAP.md) · [Previous · Receiving a byte](../../hal/docs/README.md#how-a-byte-wakes-the-cpu)

## What happens when you press Return?

At `*`, type `help` and press Return. The [host console](../../tools/q35.py)
sends the four letters followed by carriage return and line feed. The guest
receives six bytes. You get one response. Here's where the extra byte goes.

1. In [monitor.c](../monitor.c), start in `monitor` at the bottom.
   `console_read` supplies a source and a byte or error. The loop converts
   lowercase ASCII to uppercase while collecting the command.
2. Carriage return ends the command. The loop adds a zero byte to make a
   C string. It remembers the carriage return so it can consume a following
   line feed without issuing a second prompt.
3. `command` splits the line in place and checks the word count before
   acting. `HELP` is one word. `HELP EXTRA` cannot match that branch.
4. `text` passes each reply byte to `character`. That function records
   text for the optional [display](../../display/docs/README.md) and calls
   [`put_byte`](../stream.c). The console stream has no memory store, so
   the HAL sends the byte through COM1.
5. `prompt` paints the changed cells and cursor before sending `*` on
   COM1. The screen also shows the edited command, saved before the
   parser split it. Sending that echo back over COM1 would duplicate
   the host's own line editing.

A raw byte stream can contain a carriage return, a star or an entire
command by chance. Only the human-readable functions above call the
renderer. `put_byte` itself can send any value without moving the cursor.
The [host check](../../display/tests/test_display.c) exercises all 256
values between two prompts in the real monitor loop.

The [command list](../README.md#at-the-prompt) describes the operations you
can try now. The host handles `:break` separately over the emulator's control
connection. The guest sees a line condition. It discards the partial command
without treating a zero byte as BREAK.

## Two inputs at one prompt

Follow [a PS/2 key press](../../hal/docs/README.md#how-the-keyboard-wakes-the-cpu)
back to `monitor`. The HAL returns a pair. The source is `KEYBOARD`
and the byte is `h`. The source selects one of two line buffers.
`edit` folds the letter to uppercase and `preview` shows **H** immediately.
The [renderer](../../display/docs/README.md) draws the draft over the prompt
without adding those letters to the permanent text yet.

Each buffer has its own length, invalid flag and carriage-return flag.
A serial line feed can complete a serial CR LF pair even if somebody
presses a local key between the two bytes. Backspace affects only the
selected buffer. Overflow stays invalid through the next Return, even
if the operator deletes characters.

On Return, `submit` commits just that one line to the display and runs
the same parser for both devices. A serial reply can scroll while the
local draft waits in RAM. The next `prompt` paints the draft again.
Try the [two-input example](../README.md#use-the-keyboard).

## Why the failure is useful

Try `TEST FAIL`, then `HELP`. Follow `test_failure` in
[monitor.c](../monitor.c). It gives a memory [stream](../stream.h) two
bytes of backing storage but permission to write only the first.

| Operation | Length | Storage in hex | Failed |
| --- | --- | --- | --- |
| Start | 0 | `00 AA` | No |
| Append A | 1 | `41 AA` | No |
| Attempt B | 1 | `41 AA` | Yes |

The second byte is a sentinel. If it changes, the writer crossed its
boundary. The expected error proves the write was refused, the recorded
length stayed correct and the sentinel survived. The next `HELP` checks
that the command loop can still accept input.

## How a physical address becomes an array index

Use the address in your own `STATUS` output. If scratch begins at
`12F000`, then `POKE 12F02A 41` writes byte `41` at offset `2A`.
Try `PEEK 12F02A` to read it back. Both numbers use hexadecimal.

The parser checks for overflow before adding each digit. The memory
routine subtracts the page base and checks the resulting unsigned index
before using it. An address just below the page becomes a very large
index. This also prevents incidental access to device registers.
[The guest tests](../../tools/check_guest.py) check both ends of the page
against QEMU's view of physical RAM.

Return to the [context map](../../CONTEXT-MAP.md) or read the
[proposed binary protocol](../serial-protocol.md).
