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

## Follow a named buffer

Try the [operator example](../README.md#try-a-named-buffer). At
`CREATE SOURCE 64K`, [`command`](../monitor.c) hands two strings to
[`buffer_create`](../buffers.c). The monitor already owns the backing
RAM. The linker reserved 2 MiB of zero-initialized storage in the image.
The [kernel](../../microkernel/docs/README.md#read-a-line-of-map) counted
it at boot. No EFI call is possible or needed at this point.

1. Normalize the name and check for a duplicate. Read the digits in
   decimal. To add a digit, first check that the current count is at
   most `(SIZE_MAX - digit) / 10`. Check the suffix before multiplying
   by 1,024 or 1,048,576. Either operation could wrap a huge request
   into a surprisingly small one.
2. Check that a name slot and enough pages remain. Every failure so far
   leaves the inventory untouched. For 64 KiB we need 16 pages. A one-byte
   reservation costs one page, but its capacity stays one byte.
3. Fill the slot's page list from free pages. A hole left by `DROP` is
   usable even if the next page is occupied. Each list can hold 512
   two-byte page numbers. All sixteen lists cost 16 KiB inside the image.
4. Assign a fresh ID last. The single monitor loop is the only writer.
   A later operation resolves that ID again. A name can be reused, but
   a saved ID for the old buffer must fail after `DROP`.

### Which bytes can I read?

After the name, `put source 42 49 4C 4C 59` gives [the byte parser](../hex.c)
the rest of the line. It skips spaces only between pairs. The first pass
counts and checks all five pairs. `buffer_begin` then checks the full
count against the reservation. Only the second pass writes bytes. A bad
last digit therefore leaves the buffer ready for another attempt.
`poke` takes a single hex number, so a single digit is legal there.

`buffer_append` checks against capacity
before writing. `buffer_read` checks against the actual length before
reading. Only after that check does `at` divide an offset by 4,096 to
find its page and use the remainder to select one byte. For example,
offset `1002` in hex selects byte 2 of the second page. In this example
the five-byte result makes that offset invalid.

| State | What it means |
| --- | --- |
| `EMPTY` | Capacity is reserved. A producer can start. |
| `IN USE` | A program has pinned an image or input, or a writer owns the reservation. Replacement, export and `DROP` are refused. |
| `COMPLETE` | The writer succeeded and met its byte commitment. A zero-byte result is possible. |
| `INCOMPLETE` | The writer failed, stopped early or ran out of space. The prefix remains inspectable. |

On [a program launch](program.md#choosing-streams), `reserve_streams`
pins a complete source before starting either writer. Failed admission
unwinds the pins. After Process releases access, `release_program`
restores the input and image and judges each destination independently.

The interactive `PUT` finishes during one command. The [host tests](../tests/test_buffers.c)
exercise the intermediate and failed states, including a writer that
claims success after a failed append. The [guest checks](../../tools/check_buffers.py)
use QEMU to confirm that physical `POKE` cannot reach the buffer and
that dropping it clears its pages before another reservation uses them.

## How place bounds the copy

[`place`](../monitor.c) defaults to the physical address of the monitor's
aligned 4 KiB scratch array. A supplied hex number replaces that origin.
[`buffer_place`](../buffers.c) requires a complete source, just as `save`
does. The command loop owns the buffer until the copy finishes. The
copy needs no new reservation, pin, relocation or change to the page tables.

Subtract the base only after rejecting a lower address. For an offset
inside the page, at most `4096 - offset` bytes fit. Comparing the length
with that remainder avoids adding to an unchecked address. At offset
`FFD` three bytes fit exactly. At `FFE` the same copy would cross the
boundary. A successful copy has a positive length, so the monitor can
safely print the inclusive last address.

Run `make test-buffers billy` for the [host boundary tests](../tests/test_buffers.c)
and [Q35 checks](../../tools/check_billy.py). The host reads the entire
physical page over QMP after each attempt and walks the live mappings
before and after placement.

## Interrupt an upload

Run [the experiment](../README.md#try-break-during-an-upload) with
`make recovery`. One `LOAD CUT` crosses three boundaries.

1. **From text to binary.** [`transfer`](../monitor.c) resolves the name
   and claims the empty buffer. Only then does [`receive_upload`](../transfer.c)
   send `READY LOAD`. The editor submitted the command on CR, so the next
   byte may be its LF. After that, the very next byte must be SOH (`01`).
2. **From wire length to RAM.** The characters `1` and `0` count ten
   payload bytes in decimal. At STX (`02`), the receiver switches to a
   counting loop. Even a second STX or an entire line like `DROP CUT`
   is ordinary data here. The receiver updates the checksum over the
   original digits, STX and payload as it goes. It checks the remaining
   [frame fields](../serial-protocol.md#binary-frame) before publishing.
3. **From failure to inspection.** After five bytes the HAL reports BREAK.
   The receiver keeps this event in an `int`. Converting `-1` to a byte
   too soon would append `FF`. Instead, `frame` returns false and its
   local length and checksum disappear. `buffer_finish` keeps five bytes
   marked `INCOMPLETE` before the host even sees NAK.

There is no path back to the editor inside this loop. The [HAL waits for
a new connection](../../hal/docs/README.md#why-a-fifo-flush-isnt-enough).
The first new byte must be ENQ. The ACK now confirms only that the
link is usable. Try `PEEK CUT 4` and `PEEK CUT 5` to find the last
produced byte and the first unavailable one.

The screen shows `COMPLETE` or `INCOMPLETE` beside the command history.
Only the host receives the wire replies. Binary data never goes through
the text renderer. The [live test](../../tools/check_recovery.py) compares
the guest's pixels with this exact history.

## Follow a file through COM1

Try [the boot file round trip](../README.md#transfer-host-files). For
`:save IMAGE .build/returned.efi`, [the host](../../tools/artifacts.py)
sends `SAVE IMAGE FRAMES`. Three checks happen before a file can appear.

1. **Is there a result?** [`buffer_export`](../buffers.c) refuses an empty
   reservation and a live producer. Only `SAVE` can read a complete result.
   Only `DUMP` can extract an incomplete one. The command loop owns the
   source for the entire exchange. No other command can drop or edit it.
2. **How many bytes?** In [`send_frames`](../transfer.c), imagine 4,097
   produced bytes inside 128 KiB. The header announces decimal `4097`.
   After ACK the sender reads offsets 0 through 4,095 for record 0.
   After the next ACK it reads offset 4,096 for record 1. It never
   visits the unused tail. The 4 KiB wire limit sets the transfer size
   independently of where the buffer's physical pages happen to live.
3. **Did the file survive?** [`send_frame`](../transfer.c) updates two
   checksum accumulators as each payload byte passes through a register.
   The inner one starts over for each record. The outer one follows all
   4,097 file bytes. Swapping two full records and fixing their indices
   could fool the inner checks. The outer check still sees the change.

Look at [the ten-byte trace](../serial-protocol.md#multiple-frames).
The first `1C` opens the file. Another `1C` occurs inside its payload.
At that point the CPU is in a counted loop, so it copies the byte into
RAM without checking whether it looks like a separator. The last `1C`
is structural again because the receiver has already consumed the
declared number of bytes and checked the final checksum.

[The export path](../../hal/serial.c) uses `serial_write_data` to notice
a line error even while sending. Failure returns through the same link
recovery as an upload. No export calls `buffer_finish`. A successful
diagnostic copy therefore leaves the failed producer's state untouched.

## How EXAM reads a row

Follow [`examine`](../monitor.c) with [the operator examples](../README.md#examine-memory).
The argument count selects the source, just as it does for `PEEK`.
This lets a buffer named `FACE` coexist with hexadecimal addresses.

- `EXAM BOOT FF9` reads seven bytes from the end of the first logical
  page and nine from the next page for its first row. [`buffer_read`](../buffers.c)
  checks the produced length before each lookup. The next physical page
  could belong to a different buffer.
- `EXAM 12FFFF` uses [`scratch_offset`](#how-a-physical-address-becomes-an-array-index)
  just like `PEEK` and `POKE`. If this is the last address in the scratch
  page, the first read succeeds and the next index reaches the stop limit.

The loop fills one 16-byte array, then `exam_row` uses those same bytes
for both views. For a byte like `4D`, shifting right four bits selects
the digit `4` and masking the low four bits selects `D`. The ASCII side
shows `M`. A line feed (`0A`) becomes a dot so it cannot split the row.
The host [recognizes the prompt](../../tools/q35.py) only at the start
of a line, leaving any `*` inside the ASCII column alone.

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
[binary protocol](../serial-protocol.md).
