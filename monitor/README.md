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
| `TEST USER` | [Return the ring 3 code selector](../hal/docs/user.md) as the exit status. |
| `READ block` | [Read one 512-byte block](../driver/docs/README.md#read-a-block) from the matched boot disk. The block number is decimal. |
| `TEST NVME` | [Start the isolated driver](../driver/docs/README.md) and report controller identity and namespace geometry. |
| `TEST DRIVERFAULT` | Take a user fault with the disk enabled, then stop it and revoke the binding. |
| `TEST TIMER` | [Preempt and resume](../hal/docs/user.md#take-the-cpu-back) a loop four times, then contain its deliberate fault. |
| `TEST FAULT` | Try a user write to monitor scratch and report the protection fault. |
| `TEST FAIL` | Write two bytes into a one-byte stream, report the expected failure and return to the prompt. |
| `STATUS` | Show frame counts, stack budget, COM1 interrupt count, NVMe state, [DMA results](../hal/docs/dma.md), boot source, physical scratch range and free buffer RAM. |
| `REGS` | Inspect a [read-only target snapshot](docs/program.md#how-the-target-participates) or sample the running monitor. |
| `RUN name input [output [log]]` | Read a complete buffer, optionally producing [two independent results](docs/program.md#which-result-can-another-tool-use). Use `-` to omit any stream. |
| `RUN name - - log` | Supply diagnostics alone. No stream defaults to the console. |
| `RUN name - output log` | Give the program separate [output and diagnostic buffers](docs/program.md#keeping-diagnostics-separate). Both must be empty. |
| `RUN name - output` | Grant the uploaded program write access to an empty [output buffer](docs/program.md#writing-a-byte). |
| `RUN name` | [Launch an uploaded executable](#run-an-uploaded-program) in ring 3. |
| `CONT`, `ABORT` | Resume a safe suspended program or terminate it and release its resources. |
| `MAP` | Print the GPT disk GUID in disk byte order, device and file paths, and the final EFI region map. |
| `CREATE name size` | Reserve an empty buffer. Use decimal bytes, `K` for KiB or `M` for MiB. |
| `BUFFERS` | List names, readable lengths, capacities and states, then show free space in the pool. |
| `put name bytes` | Finish an empty buffer with compact or space-separated hex pairs. Use `-` for a complete zero-byte result. |
| `LOAD name [FRAMES]` | Receive a [binary artifact](serial-protocol.md#binary-frame) from COM1 in an empty buffer. |
| `SAVE name [FRAMES]` | Export exactly the produced bytes of a complete buffer. |
| `DUMP name [FRAMES]` | Extract incomplete bytes for diagnosis. The buffer remains incomplete. |
| `place name [address]` | [Copy the complete buffer to scratch](#place-bytes-in-scratch) and report its physical range. |
| `go address` | [Give up the machine](#give-up-the-machine) at a hexadecimal entry in physical scratch. Enter ends every recovery guarantee. |
| `PEEK name offset` | Read one byte at a hexadecimal offset from the start of the buffer. |
| `EXAM name offset` | [Show up to 64 bytes](#examine-memory) from a hexadecimal buffer offset. |
| `EXAM address` | Show up to 64 bytes starting at a physical address in the scratch range printed by `STATUS`. |
| `DROP name` | Erase and release a buffer with no active user. |
| `POKE address byte`, `PEEK address` | Change or read one byte in the monitor's 4 KiB scratch page. Both arguments are hexadecimal. All other addresses are refused before access. |

For example, if `STATUS` reports `Physical scratch 12F000-12FFFF`, enter
`POKE 12F000 2A` and then `PEEK 12F000`. The address can change between builds.
Scratch is volatile. BREAK at the prompt discards a partial command.
## Run an uploaded program

From MD-Core, run `python3 -B tools/program.py .build` and `make run`
or `make keyboard`. Use the terminal for this example. The host reads
the file and sends the two BREAK signals over QMP. Everything else
executes on the guest.

```text
CREATE LOOP 4K
:load LOOP .build/SPIN.EXE
RUN LOOP
:break
REGS
CONT
:break
REGS
ABORT
BUFFERS
```

Compare RAX at the two stops. It counts loop iterations. While suspended,
the image stays in use and `REGS` shows the process. A second launch or
`DROP LOOP` is refused. An unsafe stack or instruction pointer prevents
continuation. `ABORT` discards private execution state and leaves the
uploaded image complete. Try `EXIT.EXE` in another buffer for exit 42.
Read the [accepted PE32+ subset](docs/program.md) before trying other images.

To pass a result to another program without a host transfer, follow
[copy and count](../programs/docs/README.md). The full form is
`run name input output log`. Each slot takes a different buffer. The
input must be complete and both destinations must be empty. During
BREAK, inspect the bytes with `exam` and the pins with `buffers`.
The source and executable survive an abort. Only completed results
can be saved or passed on.

## See the framebuffer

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

### Enter bytes by hand

```text
create test 5
put test 00 48 31 c0 fG
put test 00 48 31 c0 fF
exam test 0
```

The first attempt reports `Expected hex byte pairs`. The next succeeds
and shows `00 48 31 C0 FF`. For the same result in a fresh empty buffer,
enter `004831C0ff` or `00 4831 c0 FF`. Spaces may separate complete
bytes. Splitting a pair as `4 8` fails. A lone `-` finishes a zero-byte
result. Omission leaves the buffer empty.

`put` works on both consoles. The 79-character command
limit includes the verb, name and spaces. A malformed or oversized
value leaves the buffer empty. To replace completed data, choose a new
name or explicitly drop and recreate the old one. Reset loses the entire
inventory. [Follow the reservation in C](docs/README.md#follow-a-named-buffer).

## Place bytes in scratch

Enter these commands on a fresh boot.

```text
status
create test 64
put test 4831c0
place test
exam test 0
```

Read the physical scratch range from `status`. The first `place` uses its
base. For example, on a guest reporting `36E000-36EFFF`, the monitor
prints `Placed 36E000-36E002  3 bytes`. The other 61 bytes of capacity
stay out of the copy. Inspect it with `exam 36e000`.

To choose the origin, add hex `2B` to **your** scratch base. On that same
guest, `place test 36e02b` reports `Placed 36E02B-36E02D  3 bytes`.
After `drop test`, `exam 36e02b` still starts with `48 31 C0`. Substitute
the addresses from the running guest throughout.

The monitor refuses a zero-byte result because it has no range to show.
An unavailable source or even a one-byte spill leaves scratch unchanged.
[Placement](docs/README.md#how-place-bounds-the-copy) leaves the page
writable and non-executable and returns to the prompt.

### Patch a copy

On a fresh guest, find the scratch base with `status`. Add hex `20` and
use the result as the origin. These commands use the observed base
`36E000`. Replace the addresses if yours differs. Use the first address
printed by `place` for the physical view and add one to edit the second byte.

```text
create test 16
put test b0 41 f4
place test 36e020
exam test 0
exam 36e020
peek 36e021
poke 36e021 c1
exam 36e020
exam test 0
place test 36e020
drop test
peek 36e021
poke 36e021 80
```

Both views start with `B0 41 F4`. The first patch changes only the
physical copy to `B0 C1 F4`. The second placement restores `41`. Dropping
the buffer leaves that byte available to inspect and change to `80`.
This whole exercise stays at the prompt with scratch non-executable.

The [two-console check](../tools/check_billy.py) in `make billy` starts
typing `ex` over COM1, submits the patch from the keyboard, then finishes
`am 36e020` over COM1. Both consoles show the new byte. Compare
`.build/patch-keyboard.png` and `.build/patch-serial.png`.

For a complete program with a visible result, try [Billy Gets the Computer](docs/billy.md).

## Give up the machine

**Use only the disposable developer guest.** From MD-Core run `make run`.
The moment you submit a recognized `go`, even with a bad address, you
give up the monitor. There is no confirmation. Expect to lose the prompt,
BREAK, all buffers and any parked program. The destination runs with
kernel privileges. For a protected program, use [`run`](#run-an-uploaded-program).

Enter `status` first. For a scratch base of `36E000`, try this exact
sequence. Otherwise substitute your base plus the same hex offsets.
The first halt catches an accidental start at the base.

```text
poke 36e000 f4
poke 36e041 66
poke 36e042 ba
poke 36e043 f8
poke 36e044 03
poke 36e045 b0
poke 36e046 21
poke 36e047 ee
poke 36e048 f4
go 36e041
```

The first four bytes load COM1's data port `03F8` into DX. `B0 21` puts
the ASCII exclamation mark in AL. `EE` sends it to that port. `F4` halts
with maskable interrupts disabled. Look for exactly `!` on COM1, with
no newline or prompt. The [Q35 test](../tools/check_billy.py) also checks
the halted instruction pointer at `36E049`.

Type the host command `:quit` or interrupt the runner, then run
`make run` again to start from a fresh disk snapshot. A preparation
failure can end QEMU on its own. See the [machine state at entry](../hal/docs/README.md#what-go-leaves-running).

## Examine memory

Use either the keyboard or COM1. Both forms of `EXAM` start at the
exact hexadecimal position you give them. Each row holds 16 bytes in two
groups of eight, followed by printable ASCII. A dot stands for a byte
outside `20` through `7E` hex. Unavailable bytes leave blank cells.

With the five bytes from [the buffer example](#try-a-named-buffer),
try this before dropping `SOURCE`.

```text
*EXAM SOURCE 0
00000000  42 49 4C 4C 59                                    |BILLY           |
```

Run `make artifacts Q35_ARGS=--serial` to examine the monitor's own
boot file. Here is the view from one build.

```text
*EXAM BOOT 40
00000040  0E 1F BA 0E 00 B4 09 CD  21 B8 01 4C CD 21 54 68  |........!..L.!Th|
00000050  69 73 20 70 72 6F 67 72  61 6D 20 63 61 6E 6E 6F  |is program canno|
00000060  74 20 62 65 20 72 75 6E  20 69 6E 20 44 4F 53 20  |t be run in DOS |
00000070  6D 6F 64 65 2E 24 00 00  50 45 00 00 64 86 04 00  |mode.$..PE..d...|
```

Continue with `EXAM BOOT 80`. On this guest, `EXAM CUT FF0` shows the
last 16 bytes of an interrupted upload. `EXAM CUT 1000` is beyond its
produced length. Reading a prefix leaves it incomplete.

For physical scratch, run `STATUS` first. If it shows `12F000-12FFFF`,
try `POKE 12FFFF 2A` followed by `EXAM 12FFFF`. Substitute the last address
from your own guest. Expect one byte, `2A`, and a literal star in the
ASCII column. The [reader](docs/README.md#how-exam-reads-a-row) stops
before crossing the page.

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
Add `Q35_ARGS=--serial` to inspect `BOOT` (the boot image), `ALL`
(every byte value) and `CUT` (one good record before BREAK) in that guest.

## Try BREAK during an upload

Run `make recovery` for the full [Q35 demonstration](../tools/check_recovery.py).
The host starts a ten-byte upload, sees `BILLY` in guest RAM, then sends
BREAK. It tries to drop the buffer and write to scratch before allowing
the guest back to the prompt. Inspect `.build/interrupted.png` and
`.build/recovery.png`. The surviving five bytes belong to `CUT`.
All ten bytes of `CHECKSUM` arrived, but its checksum failed.

Use `make recovery Q35_ARGS=--serial` to stay at the COM1 prompt after
the checks. Both demos also accept `--keyboard` for a desktop window.
All seven reservations remain available.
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

**Independent input, shared output** is a [monitor guarantee](https://github.com/Mega-DOS/MD-Design/blob/main/docs/specs/07-microkernel-and-hal.md#machine-monitor).
Each device edits and submits its own line. Both see each ordinary reply
and the next prompt once, in order. The framebuffer shows local edits and
submitted commands. COM1 receives no typing echo. A reply can scroll the
entire screen without losing either draft. [Binary transfers](#transfer-host-files)
reserve COM1 and cancel local editing.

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
