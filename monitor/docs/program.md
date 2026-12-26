# Stage 0 program image

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

`RUN name [input [output [log]]]` reads a complete program image from
a named monitor buffer and validates the entire image before execution. [The microkernel](../../microkernel/process.c) owns the
private pages and grants. [The HAL](../../hal/docs/user.md) owns the saved
CPU state and controls entry.

## How the target participates

The [target interface](../target.h) binds directly to the selected port.
The [x64 implementation](../../hal/x86_64/presentation.c) supplies the PE
machine, native subsystem, fixed base, text offset and entry alignment.
The [parser](../program.c) checks these alongside the shared bounds before
`RUN` pins anything. A port must also provide a working user entry ABI.
An ARM64 machine field alone cannot enable execution.

`REGS` displays a copy when a program is stopped. Only Process can
authorize `CONT`. The [Q35 report](../../hal/q35/evidence.c) uses saved
controller and VT-d results for `STATUS`. It never restarts a device.
The monitor still owns command spelling, both drafts, grants and the
[completion rules](#which-result-can-another-tool-use).

Run `make test-target` for the [alternate console](../tests/test_target.c)
and [image cases](../tests/test_program.c). Run `make native` for the Q35
uploads, BREAK and storage reports.

## Accepted image

The validator accepts a native AMD64 PE32+ image with one `.text`
section at RVA `0x1000`, image base `0x40000000`, image size 8192 bytes,
section alignment 4096, file alignment 512 or 4096, and a 4096 byte initial
stack reserve and commit. The aligned headers must fit below `.text` in memory.
The optional header has zero data directories. The
section is initialized, readable and executable, but not writable. Its raw
extent is at most one page and can include file-alignment padding. The entry
must fall inside the initialized virtual size, never in padding or zero-fill.

The validator stages the complete logical `.text` bytes in its own 4096 byte
page. Process copies only a validated image into its private code page, which
the HAL maps RX at `0x40001000`. The returned entry is an offset within that
page. The launch stub supplies `RCX = MDLP` and
the record length in RDX (48 bytes plus 16 per supplied stream, up to 96).
The initial stack top is `0x40006000`. The image base page is reserved
for the image layout and the stack occupies the next usable page
after its lower guard. The validator does not perform relocations, map pages,
create a process or interpret imports, resources, TLS, exception metadata,
additional sections or general Windows PE behavior. Those requirements are
refused.

`program_load` accepts a live buffer ID and returns a read-only view of its
staging page, logical length and entry. It checks every file range before
reading through the public buffer interface, returns a short printable reason
on failure, and retains no buffer reference. Process copies the view before
execution. A later load may reuse that staging page. The monitor must keep a source
buffer in use for the duration of copying if concurrent buffer mutation is
later introduced. Stage 0 is
single-threaded, so the current monitor command loop supplies that exclusion.

## Choosing streams

`run copy source dest log` pins the image and the complete source, then
starts two writers in distinct empty reservations. All four names must
refer to different buffers. A refusal leaves their original states intact.
Omit trailing roles or use `-` in any slot. For example, `run count source`
has input alone and `run producer - - log` has diagnostics alone. A missing
role has no grant or implicit fallback. A complete zero-byte input has a
grant and immediately returns EOF on a positive read.

The read-only [A5 record](https://github.com/Mega-DOS/MD-Design/blob/main/docs/specs/04-execution-abi.md#launch-record)
has a 48-byte header. At offset 32, read the grant count. Starting at 48,
read that many entries of four little-endian 32-bit fields each. Each role
appears at most once. Look up the local handle by role on every launch.

| Role | Current handle | Rights | Interface flags |
| --- | --- | --- | --- |
| 1 · input | 10 | 1 · read | `0x00010100` |
| 2 · output | 11 | 2 · write | `0x00080100` |
| 3 · diagnostics | 12 | 2 · write | `0x00080100` |

These grants permit no delegation. The kernel keeps the backing buffer
identities private. The same number in another Process has meaning only
under that Process's own grants. [The C examples](../../programs/docs/README.md)
check lengths, roles and rights before using a handle.

## Counted raw transfers

The x86-64 Stage 0 binding uses `int 81h`. It passes only registers.

| Register | On entry | On return |
| --- | --- | --- |
| RAX | 2 to write, 3 to read | 0 success, 1 invalid request or access, 2 full, 3 EOF |
| RCX | Process-local handle | Preserved |
| R8 | Requested byte count from 0 through 8 | Exact number transferred |
| RDX | Write data or zero for a read | Preserved for writes, returned data for reads |

Use the least significant byte first. Unused bytes on read return zero.
Other general registers and saved flags are preserved. Zero-length requests
check the handle and direction but consume nothing, even at EOF. Each launch
starts at source byte zero. A read stops at the produced length. The final
bytes return success, then positive reads repeatedly return EOF with count
zero. There is no text conversion or special end byte.

A write that runs out of space returns status 2 with the accepted count,
possibly zero. The prefix stays inspectable. An invalid count on a granted
writer or a short write records a loss for that writer. A missing counted
handle or wrong direction returns status 1 with zero progress. BREAK takes
effect after the call's result and position are saved. `cont` starts at
the next instruction, so the tool must use the returned count exactly once.

## Writing a byte

Generate the examples with `python3 -B tools/program.py .build`. Start
`make run` and enter these commands. The host handles the two colon commands.

```text
CREATE HELLO 4K
:load HELLO .build/HELLO.EXE
CREATE DEST 4K
RUN HELLO - DEST
EXAM DEST 0
:save DEST .build/hello.txt
```

The dash leaves input absent. The program writes exactly `Hello, Mega-DOS!`
(16 bytes, no newline). Choose a fresh host filename for each export.
A second run needs another empty destination. Bare `RUN HELLO` exits 1
because it received no output grant.

HELLO scans the launch record for role 2 and reads its local handle.
Without it the program exits 1, even if it received a diagnostic grant.

For this Stage 0 byte call, put 1 in RAX, the handle in RCX and the byte
(0 through 255) in RDX. Zero the upper bits. Execute `int 81h`. The CPU
saves the following instruction address. The x64 port returns 0 in RAX for a
successful append or 1 for failure. The other general registers and saved
flags are preserved. No program address is passed. The original byte call
treats an unknown handle as an output failure when output was granted. See the
[HELLO generator](../../tools/program.py) for the instructions.

Exit with `int 80h` and status in RAX. The trap binding is local to Stage 0.

## Keeping diagnostics separate

Generate the examples as above. In a fresh monitor session, give MIX
three bytes of output space and five bytes for its diagnostic message.

```text
CREATE MIX 4K
:load MIX .build/MIX.EXE
CREATE BIN 3
CREATE LOG 5
RUN MIX - BIN LOG
EXAM BIN 0
EXAM LOG 0
:save BIN .build/mix.bin
:save LOG .build/mix.log
```

The Monitor checks both reservations before starting either writer. Each
name must identify a different empty buffer. The two `EXAM` commands show
what the program wrote, even though it switched streams between bytes.

| Buffer | Bytes in hex | Meaning |
| --- | --- | --- |
| BIN | `00 80 FF` | Three binary bytes, including a zero |
| LOG | `52 75 6E 0D 0A` | The word `Run` followed by CR and LF |

Neither stream prints to the console. Both consoles show the Monitor's
ordinary launch and exit messages. A completed LOG uses `SAVE` just like
a completed BIN. Each export ends at that buffer's own produced length.

### How MIX chooses a stream

With just the two writers, the count at offset 32 is 2. Their entries
start at 48 and 64. An input shifts both by 16 bytes. The [MIX example](../../tools/program.py)
searches for roles 2 and 3 and saves their handles in ESI and EDI before
writing any bytes. For each call, copying one handle into ECX clears the
upper half of RCX. MIX exits 1 if either writer is missing or a write fails.

### Inspect a failed run

After the successful example, try a one-byte log.

```text
CREATE NEXT 3
CREATE SHORT 1
RUN MIX - NEXT SHORT
EXAM SHORT 0
:dump SHORT .build/short
```

Only the initial `R` fits. MIX remembers the first error and exits 1.
The host saves that single byte in `.build/short.incomplete`. NEXT still
contains all three binary bytes. It stays incomplete because MIX exited 1.

### Which result can another tool use?

Apply [the stream rules](https://github.com/Mega-DOS/MD-Design/blob/main/docs/specs/12-streams-and-pipes.md#independent-results)
to each supplied destination separately. A complete result can be empty.

| Observation | Output | Log |
| --- | --- | --- |
| Exit 0, both fit | Complete | Complete |
| Exit 0, only log overflows | Complete | Incomplete |
| Exit 0, only output overflows | Incomplete | Complete |
| Orderly nonzero exit | Incomplete | Complete if every log write succeeded |
| Both overflow, fault or `abort` | Incomplete | Incomplete |

The monitor prints `Output incomplete` or `Diagnostics incomplete` for each
loss before the exit or fault report. A missing destination has no result.
Use `exam` and `:dump` on an incomplete prefix. Only complete buffers can
be saved, run or used as input. BREAK keeps the image, source and writers
in use. `cont` preserves positions and losses. `abort` retires access before
restoring the image and source and releasing both incomplete results.

## Operator examples

Run `python3 -B tools/program.py [directory]` to write `HELLO.EXE`, `MIX.EXE`,
`SPIN.EXE` and `EXIT.EXE`. SPIN increments RAX forever without changing RSP. EXIT requests
status 42 through the initial Stage 0 `int 0x80` exit stub. These examples
exercise the envelope and are not a general compiler or linker output claim.

Follow [the operator example](../README.md#run-an-uploaded-program).
The [guest checks](../../tools/check_program_image.py) upload valid and malformed
images, inspect user mappings and the launch record, interrupt the same
program twice and verify that a stale or unsafe continuation is refused.
