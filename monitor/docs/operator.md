# Operate the Q35 monitor

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

[Follow a command in C](README.md) · [Serial protocol](serial-protocol.md)

## At the prompt

[Boot the disposable disk](../../docs/README.md#run-the-monitor). After firmware I/O
ends, the [HAL](../../hal/docs/README.md) prints the monitor's output over COM1.
Commands accept up to 79 printable ASCII characters. Type commands and
subcommands in lowercase. `help` works. `HELP`, `HeLp` and `test FAIL`
return `Unknown command or arguments. Try help`. Names match exactly.
Backspace and DEL remove a character. CR LF, CR and LF end a line.
An overlong line or an invalid byte invalidates the entire command.

| Command | What to expect |
| --- | --- |
| `help` | List available operations. |
| `test user` | [Return the ring 3 code selector](../../hal/docs/user.md) as the exit status. |
| `read block` | [Read one 512-byte block](../../drivers/docs/README.md#read-a-block) from the matched boot disk. The block number is decimal. |
| `test nvme` | [Start the isolated driver](../../drivers/docs/README.md) and report controller identity and namespace geometry. |
| `test driverfault` | Take a user fault with the disk enabled, then stop it and revoke the binding. |
| `test timer` | [Preempt and resume](../../hal/docs/user.md#take-the-cpu-back) a loop four times, then contain its deliberate fault. |
| `test fault` | Try a user write to monitor scratch and report the protection fault. |
| `test fail` | Write two bytes into a one-byte stream, report the expected failure and return to the prompt. |
| `test conventional` | Hold and stamp every free conventional frame. |
| `test frames` | Hold and stamp all remaining free frames. A new upload can still be staged but cannot run until a frame is available. |
| `test release` | Return all pressure-test frames. A [suspended stack](../../microkernel/docs/frames.md) stays owned. |
| `status` | Show boot and live frame counts, peak ownership, suspended stack address, [PCIe window](../../hal/docs/README.md#where-the-pcie-window-came-from), optional [display mode](../../hal/docs/README.md#which-video-pages-are-safe), stack budget, COM1 interrupts, NVMe state, [DMA results](../../hal/docs/dma.md), boot source, physical scratch range and free buffer RAM. |
| `regs` | Inspect a [read-only target snapshot](program.md#how-the-target-participates) or sample the running monitor. |
| `run name input [output [log]]` | Read a complete buffer, optionally producing [two independent results](program.md#which-result-can-another-tool-use). Use `-` to omit any stream. |
| `run name - - log` | Supply diagnostics alone. No stream defaults to the console. |
| `run name - output log` | Give the program separate [output and diagnostic buffers](program.md#keeping-diagnostics-separate). Both must be empty. |
| `run name - output` | Grant the uploaded program write access to an empty [output buffer](program.md#writing-a-byte). |
| `run name` | [Launch an uploaded executable](#run-an-uploaded-program) in ring 3. |
| `cont`, `abort` | Resume a safe suspended program or terminate it and release its resources. |
| `map` | Print the GPT disk GUID in disk byte order, device and file paths, and the final EFI region map. |
| `create name size` | Reserve an empty buffer. Use decimal bytes, `K` or `k` for KiB, `M` or `m` for MiB. |
| `buffers` | List names, readable lengths, capacities and states, then show free space in the pool. |
| `objects dest a b [c [d]]` | [Collect two to four complete objects](#collect-guest-objects-for-ld) in an empty buffer for the experimental linker. |
| `put name bytes` | Finish an empty buffer with compact or space-separated hex pairs. Use `-` for a complete zero-byte result. |
| `load name [frames]` | Receive a [binary artifact](serial-protocol.md#binary-frame) from COM1 in an empty buffer. |
| `save name [frames]` | Export exactly the produced bytes of a complete buffer. |
| `dump name [frames]` | Extract incomplete bytes for diagnosis. The buffer remains incomplete. |
| `place name [address]` | [Copy the complete buffer to scratch](#place-bytes-in-scratch) and report its physical range. |
| `go address` | [Give up the machine](#give-up-the-machine) at a hexadecimal entry in physical scratch. **No guaranteed return or BREAK recovery.** |
| `go takeover` | End the session to [test a VT-d root change](../../hal/docs/dma.md#change-roots-after-a-read). **No return or BREAK.** |
| `peek name offset` | Read one byte at a hexadecimal offset from the start of the buffer. |
| `exam name offset` | [Show up to 64 bytes](#examine-memory) from a hexadecimal buffer offset. |
| `exam address` | Show up to 64 bytes starting at a physical address in the scratch range printed by `status`. |
| `drop name` | Erase and release a buffer with no active user. |
| `poke address byte`, `peek address` | Change or read one byte in the monitor's 4 KiB scratch page. Both arguments are hexadecimal. All other addresses are refused before access. |

For example, if `status` reports `Physical scratch 12F000-12FFFF`, enter
`poke 12F000 2A` and then `peek 12F000`. The address can change between builds.
Scratch is volatile. BREAK at the prompt discards a partial command.

## Run an uploaded program

Rebuild older images before uploading them. Run `make programs` for the
C tools. `RUN refused Unsupported native ABI` means the DOS layout or
[ABI record](program.md#recognize-an-x86-64-upload) disagrees with the
current profile. Recompile the source and reload the result.
Editing the header cannot change a program's registers or C type widths.

From Core, run `python3 -Bm tools.build.program .build` and `make run`
or `make keyboard`. Use the terminal for this example. The host reads
the file and sends the two BREAK signals over QMP. Everything else
executes on the guest.

```text
create LOOP 4K
:load LOOP .build/SPIN.EXE
run LOOP
:break
regs
cont
:break
regs
abort
buffers
```

Compare RAX at the two stops. It counts loop iterations. While suspended,
the image stays in use and `regs` shows the process. A second launch or
`drop LOOP` is refused. An unsafe stack or instruction pointer prevents
continuation. `abort` discards private execution state and leaves the
uploaded image complete. Try `EXIT.EXE` in another buffer for exit 42.
Read the [accepted PE32+ subset](program.md) before trying other images.

To pass a result to another program without a host transfer, follow
[copy and count](../../docs/test/guest-programs.md). The full form is
`run name input output log`. Each slot takes a different buffer. The
input must be complete and both destinations must be empty. During
BREAK, inspect the bytes with `exam` and the pins with `buffers`.
The source and executable survive an abort. Only completed results
can be saved or passed on.

If `cont` returns `CONT refused`, the program still owns its buffers.
Use `regs` and `buffers` to inspect the stop. Retry `cont` or issue
`abort` to release the reservations. After abort, use `:dump` to copy
an incomplete prefix for inspection. See [continuation refusals](program.md#when-continuation-is-refused).

## See the framebuffer

With `make display`, look at `.build/live.png` after each prompt. The
[framebuffer console](../../executive/docs/README.md) shows the accepted command
line in mint and the reply in white. It draws the edited line on submission.
Raw stream writes bypass the display.

## Try a named buffer

In `make keyboard`, enter `create source 64K` in the guest window and
`create SOURCE 1M` in the host terminal. Both inputs share the inventory.
The star is the prompt. Type the remaining lines on either console.

```text
*create source 64K
OK
*create SOURCE 1M
OK
*put source 42494c4c59
OK
*buffers
NAME                LENGTH  CAPACITY  STATE
source                   5     65536  COMPLETE
SOURCE                   0   1048576  EMPTY
Buffer RAM 983040 / 2097152 bytes free in image (4 KiB pages)
*peek source 4
source +4  59
*peek source 5
Outside buffer length
*peek Source 4
No such buffer
*drop source
OK
```

The five bytes spell `BILLY`. The Y is at offset 4 because the first
byte is at offset 0. Even with 65,536 bytes reserved, the sixth byte
has no value to read. Physical `poke` still reaches only scratch.

This build holds up to 16 names in a 2 MiB pool. Each name begins with
an ASCII letter and can contain up to 16 letters, digits, dots, underscores
and hyphens in total. Dropping `source` leaves `SOURCE` intact.
Each reservation takes whole 4 KiB pages, including a final partial page. `buffers` reports the
exact capacity and charges the rounded reservation to free space.

### Collect guest objects for LD

The private `objects` command gives guest LD one counted input. The
Monitor reads the existing AS buffers in command order. You need no
directory, new stream role or intermediate file transfer. With four
inputs and single spaces, the destination and four source names can
use 67 characters in total within the 79-character line.

Start with the matching AS and LD below. Load the [caller and helper
assembly](../../test/guest/probes/objects.py) in separate buffers named
`A.S` and `B.S`. Each starts with `.role program`. Try these commands.

```text
create A 4K
create ALOG 512
run AS A.S A ALOG
create B 4K
create BLOG 512
run AS B.S B BLOG
create PAIR 442
objects PAIR A B
create GOOD 2K
create LDLOG 512
run LD PAIR GOOD LDLOG
run GOOD
```

Expect exit 42. The caller occupies 264 bytes and the helper 162.
For a third object, assemble `THIRD` from the same fixture into `C`.
Use `create THREE 583` and `objects THREE C A B`. Give LD fresh output
and log buffers while keeping GOOD. A raw single object still goes
straight to LD.

The [buffer store](../buffers/buffers.c) checks the following rules
before writing any byte.

- Reserve a distinct empty destination. Each source must be distinct,
  complete, nonempty and available. A suspended program's pins still apply.
- Allow 16 bytes for two objects, 20 for three or 24 for four, plus the
  exact produced lengths. The [MDL0 stream](https://github.com/Mega-DOS/Buildchain/blob/ba70dc12cae6e768bca58ce7ad8830a08ce5cf11/experiments/ld/README.md#counted-input-for-the-core-experiment)
  starts with the four ASCII bytes `MDL0` and a little-endian 32-bit count.
  Each member has a little-endian 32-bit byte length followed immediately
  by its bytes. The total must fit the destination and 256 KiB.
- A refusal leaves the destination and all sources unchanged. The command
  charges no additional pages. A maximum-size destination occupies 64 of
  the pool's 512 pages: 256 KiB, or 32 pages more than the former ceiling.
  Drop it when LD no longer needs it.

Collection checks lengths and availability. LD checks the object format,
ordinary role, ABI and symbol references. Both report input numbers from
one in the original order. A complete collection can contain invalid
objects. On a failed link, keep the originals and GOOD, read the diagnostic
and discard the incomplete image before retrying with fresh destinations.
The command neither certifies a producer nor grants a privileged role.

#### Link four objects

Use [the four-member tools](../../docs/test/toolchain.md#collect-four-guest-objects)
for this separate session. Assemble the [four sources](../../test/guest/probes/four_objects.py)
as above, one at a time. Use `A` for MAIN, `H` for HELPER, `D` for DRAW
and `G` for GLYPH. Drop each source buffer after AS returns. The objects
occupy 380, 197, 255 and 162 bytes. Both orders fit in 1,018 bytes each
including framing.

```text
create PACK 1018
objects PACK A H D G
create GOOD 2560
create LDLOG 512
run LD PACK GOOD LDLOG
run GOOD
create REV 1018
objects REV G D H A
create BACK 2560
create REVLOG 512
run LD REV BACK REVLOG
run BACK
```

The caller invokes the helper, the helper calls draw and draw calls glyph.
Expect 37 + 2 + 3 = 42 in both orders. Keep GOOD and the four objects.
Drop the other results, both collections and all logs. Change 37 to 38
in GLYPH, assemble it as `E`, then repeat the first link using
`objects PACK A H D E` and a fresh image name. Expect 43 from the new
program and 42 from GOOD.

#### Repeat the guest handoff

From Core, use the [Q35 prerequisites](../../docs/test/toolchain.md#run-the-qualification)
with the clean [Buildchain revision](https://github.com/Mega-DOS/Buildchain/tree/998bb9013b422e667546a3711dc32c5b04d800c2)
in `../Buildchain` and Core writer `ac82d547e7a8ab3bd1ab0c38ef29e6761cb0c3ab`
in `../Core-cc65`. This earlier linker handles up to three members.
The [driver](../../test/native_objects.py) checks the
Apple tool identities. The separate three-generation control still uses
its own reviewed seeds.

```sh
make -C ../Buildchain assembler linker MD_CORE=../Core-cc65
make native-objects BUILDCHAIN=../Buildchain
q11="$(brew --cellar qemu)/11.2.0/bin/qemu-system-x86_64"
roms=/Applications/UTM.app/Contents/Resources/qemu
make native-objects BUILDCHAIN=../Buildchain \
  OBJECTS_ARGS="--engine-profile qemu11 --qemu $q11 --resources $roms"
```

In the printed evidence directory check `report.json`, `first.tx` and
`change.tx` alongside the returned COM1 bytes in `com1.bin`. The
[observer](../../test/q35/execution/check_objects.py) checks each upload
and command through execution. The first transfer window accepts only the
two pinned tools and three separate assembly sources. The second accepts
only the edited helper source and a legacy single-object source. Only
after each window does it [inspect the exported bytes](../../test/q35/execution/object_output.py).
Expect the same images on retry and permutation, the edited helper to
return 43, and GOOD to keep returning 42. The two-source C build remains
separate in [Core #92](https://github.com/Mega-DOS/Core/issues/92).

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
inventory. [Follow the reservation in C](README.md#follow-a-named-buffer).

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
base. For example, on a guest reporting `37D000-37DFFF`, the monitor
prints `Placed 37D000-37D002  3 bytes`. The other 61 bytes of capacity
stay out of the copy. Inspect it with `exam 37d000`.

To choose the origin, add hex `2B` to **your** scratch base. On that same
guest, `place test 37d02b` reports `Placed 37D02B-37D02D  3 bytes`.
After `drop test`, `exam 37d02b` still starts with `48 31 C0`. Substitute
the addresses from the running guest throughout.

The monitor refuses a zero-byte result because it has no range to show.
An unavailable source or even a one-byte spill leaves scratch unchanged.
[Placement](README.md#how-place-bounds-the-copy) leaves the page
writable and non-executable and returns to the prompt.

### Patch a copy

On a fresh guest, find the scratch base with `status`. Add hex `20` and
use the result as the origin. These commands use the observed base
`37D000`. Replace the addresses if yours differs. Use the first address
printed by `place` for the physical view and add one to edit the second byte.

```text
create test 16
put test b0 41 f4
place test 37d020
exam test 0
exam 37d020
peek 37d021
poke 37d021 c1
exam 37d020
exam test 0
place test 37d020
drop test
peek 37d021
poke 37d021 80
```

Both views start with `B0 41 F4`. The first patch changes only the
physical copy to `B0 C1 F4`. The second placement restores `41`. Dropping
the buffer leaves that byte available to inspect and change to `80`.
This whole exercise stays at the prompt with scratch non-executable.

The [two-console check](../../test/q35/monitor/check_billy.py) in `make billy` starts
typing `ex` over COM1, submits the patch from the keyboard, then finishes
`am 37d020` over COM1. Both consoles show the new byte. In the printed Q35 evidence directory, compare
`scenarios/billy-patch/patch-keyboard.png` and `scenarios/billy-patch/patch-serial.png`.

For a complete program with a visible result, try [Billy Gets the Computer](billy.md).

## Give up the machine

**Use only the disposable developer guest.** From Core run `make run`.
The moment you submit a recognized `go`, even with a bad address, you
give up the monitor. There is no confirmation. Expect to lose the prompt,
BREAK, all buffers and any parked program. The destination runs with
kernel privileges. For a protected program, use [`run`](#run-an-uploaded-program).

If you see `STOP  GO pending interrupt`, the HAL stopped before the jump.
Save the complete line and guest configuration for
[Core #64](https://github.com/Mega-DOS/Core/issues/64). The line records any
in-flight I/O APIC pin, the first [ISR and IRR](../../hal/docs/GLOSSARY.md)
vector with its known source,
timer state and the masked console routes. It distinguishes an injected host
case from an interrupt observed on Q35. Start a new guest.

To exercise DMA retirement, run `read 1` and then `go takeover`.
Look for a new root, two fault records and `TAKEOVER OK`. The CPU halts
for inspection. Use `:quit` to end the emulator.

For a raw jump, enter `status` first. For a scratch base of `37D000`, try this exact
sequence. Otherwise substitute your base plus the same hex offsets.
The first halt catches an accidental start at the base.

```text
poke 37d000 f4
poke 37d041 66
poke 37d042 ba
poke 37d043 f8
poke 37d044 03
poke 37d045 b0
poke 37d046 21
poke 37d047 ee
poke 37d048 f4
go 37d041
```

The first four bytes load COM1's data port `03F8` into DX. `B0 21` puts
the ASCII exclamation mark in AL. `EE` sends it to that port. `F4` halts
with maskable interrupts disabled. Look for exactly `!` on COM1, with
no newline or prompt. The [Q35 test](../../test/q35/monitor/check_billy.py) also checks
the halted instruction pointer at `37D049`.

Type the host command `:quit` or interrupt the runner, then run
`make run` again to start from a fresh disk snapshot. A preparation
failure can end QEMU on its own. See the [machine state at entry](../../hal/docs/README.md#what-go-leaves-running).

## Examine memory

Use either the keyboard or COM1. Both forms of `exam` start at the
exact hexadecimal position you give them. Each row holds 16 bytes in two
groups of eight, followed by printable ASCII. A dot stands for a byte
outside `20` through `7E` hex. Unavailable bytes leave blank cells.

With the five bytes from [the buffer example](#try-a-named-buffer),
try this before dropping `source`.

```text
*exam source 0
00000000  42 49 4C 4C 59                                    |BILLY           |
```

Run `make artifacts Q35_ARGS=--serial` to examine the monitor's own
boot file. Here is the view from one build.

```text
*exam BOOT 40
00000040  0E 1F BA 0E 00 B4 09 CD  21 B8 01 4C CD 21 54 68  |........!..L.!Th|
00000050  69 73 20 70 72 6F 67 72  61 6D 20 63 61 6E 6E 6F  |is program canno|
00000060  74 20 62 65 20 72 75 6E  20 69 6E 20 44 4F 53 20  |t be run in DOS |
00000070  6D 6F 64 65 2E 24 00 00  50 45 00 00 64 86 04 00  |mode.$..PE..d...|
```

Continue with `exam BOOT 80`. On this guest, `exam CUT FF0` shows the
last 16 bytes of an interrupted upload. `exam CUT 1000` is beyond its
produced length. Reading a prefix leaves it incomplete.

For physical scratch, run `status` first. If it shows `12F000-12FFFF`,
try `poke 12FFFF 2A` followed by `exam 12FFFF`. Substitute the last address
from your own guest. Expect one byte, `2A`, and a literal star in the
ASCII column. The [reader](README.md#how-exam-reads-a-row) stops
before crossing the page.

## Transfer host files

Run `make run`, `make display` or `make keyboard` in Core. Type these
commands **in the host terminal**, waiting for the star after each one.

```text
create IMAGE 128K
:load IMAGE .build/monitor.efi
peek IMAGE 0
peek IMAGE 1
:save IMAGE .build/returned.efi
```

The first two bytes are `4D` and `5A`, ASCII M and Z. In another shell,
run `cmp .build/monitor.efi .build/returned.efi` before rebuilding.
A successful comparison prints nothing. Choose a fresh output filename
each time. The host refuses to overwrite an existing file.

The colon belongs to the host. Type `:load`, `:save` and `:dump` in
lowercase. The host sends only the verb, exact buffer name and optional
`frames` over COM1. For example, `:save IMAGE .build/returned.efi` sends
`save IMAGE frames` and waits for `READY SAVE FRAMES`. Quote paths with spaces.
The [file client](../../monitor/tools/artifacts.py) uses one ordinary frame for
uploads up to 4 KiB and [numbered records](serial-protocol.md#multiple-frames)
for longer uploads and all file exports. Guest keyboard commands can
inspect the result. File paths stay on the host.

In `make keyboard`, type `:break` in the terminal during a long transfer
to interrupt it at a record boundary. Check `buffers`. To extract
an incomplete result, use `:dump IMAGE .build/partial`. The host writes
`.build/partial.incomplete`. Both `save` on that buffer and `:load` on a
file with this suffix are refused. A failed export leaves the original
available to try again. A failed upload needs a new empty reservation.

Run `make artifacts` for the [automated exercise](../../docs/test/regression.md#how-to-check-file-transfers).
Add `Q35_ARGS=--serial` to inspect `BOOT` (the boot image), `ALL`
(every byte value) and `CUT` (one good record before BREAK) in that guest.

## Try BREAK during an upload

Run `make recovery` for the full [Q35 demonstration](../../test/q35/monitor/check_recovery.py).
The host starts a ten-byte upload, sees `BILLY` in guest RAM, then sends
BREAK. It tries to drop the buffer and write to scratch before allowing
the guest back to the prompt. Inspect `.build/interrupted.png` and
`.build/recovery.png`. The surviving five bytes belong to `cut`.
All ten bytes of `checksum` arrived, but its checksum failed.

Use `make recovery Q35_ARGS=--serial` to stay at the COM1 prompt after
the checks. Both demos also accept `--keyboard` for a desktop window.
All seven reservations remain available.
Try `peek cut 4`, `peek cut 5` and `peek all FF`.

To interrupt a transfer yourself in `make run` or `make display`, enter
`create CUT 10` and `load CUT`. At `READY LOAD` press Return when the
host asks. The text runner sends BREAK before sending any payload.
Try `buffers`. Expect length 0 and state `INCOMPLETE`. Use a new
reservation for a retry, or explicitly drop and recreate this one.

In `make keyboard`, enter both commands in the **terminal**, then type
`:break` there after `READY LOAD`. Keyboard-only `load` is refused.
During a transfer the receiver owns COM1, cancels the keyboard draft
and ignores typing in the guest window. The [receiver](README.md#interrupt-an-upload)
returns control to the editors after verification or a fresh connection.
A pause alone never restores the prompt.

## Use the keyboard

Run `make keyboard` for a live [guest window](../../docs/test/regression.md#how-to-try-the-keyboard).
The Stage 0 guest listens on the first PS/2 port of the emulated Q35
i8042 when a display is mapped. Use the US layout, letters, number row,
punctuation, Shift, Space, Backspace, Delete and Return or keypad Enter.
Backspace and Delete both remove the last character. The cursor stays at
the end. Arrow navigation, history, shortcuts and USB keyboards are outside
this implementation.

**Independent input, shared output** is a [monitor guarantee](https://github.com/Mega-DOS/Design/blob/main/docs/specs/07-microkernel-and-hal.md#machine-monitor).
Each device edits and submits its own line. Both see each ordinary reply
and the next prompt once, in order. The framebuffer shows local edits and
submitted commands. COM1 receives no typing echo. A reply can scroll the
entire screen without losing either draft. [Binary transfers](#transfer-host-files)
reserve COM1 and cancel local editing.

Try typing `tes` in the window. Leave it there and run `status` in the
terminal. Your three letters reappear at the new prompt. Finish with
`t fail` and Return in the window. The expected short-write error proves
the original draft survived. Each input has its own 79-character limit.
Sending `:break` in the terminal cancels both drafts. Neither `:break`
nor `:quit` is a guest command.

## Who can enter

The temporary Stage 0 image boots armed. Whoever controls the designated
developer console has full access. The HAL owns the UART and its interrupt.
An ordinary console client can only read and write bytes.

The [installed-system design](https://github.com/Mega-DOS/Design/blob/main/docs/specs/07-microkernel-and-hal.md#machine-monitor)
requires an explicit boot choice. An authorized DOS debugger can request
entry with a live monitor-entry grant. The microkernel checks both the grant
and that boot choice. A successful request brings control to the developer
console. It cannot supply privileged command text. A shell, diagnostic tool
or process started by `run` gets no implicit grant. Physical BREAK remains
available independently.

The consumer design omits the monitor and every entry path, including the
panic path.
