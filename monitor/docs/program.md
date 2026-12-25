# Stage 0 program image

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

`RUN NAME` reads one completed named monitor buffer and validates the entire
buffer before execution. [The microkernel](../../microkernel/process.c) owns the
private pages and saved state. [The HAL](../../hal/docs/user.md) controls entry.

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
the record length in RDX (48 bytes without grants, 64 with output, 80 with
both output and diagnostics). The initial stack top is `0x40006000`.
The image base page is
reserved for the image layout and the stack occupies the next usable page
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

The read-only [A5 record](https://github.com/Mega-DOS/MD-Design/blob/main/docs/specs/04-execution-abi.md#launch-record)
starts with 48 bytes. The grant count at offset 32 is one for this launch.
Read four little-endian 32-bit fields at offset 48. Role 2 identifies output,
the next field is the local handle, rights 2 allow writing, and flags
`0x00080100` select the writable view without delegation. Use the supplied
handle, even though today's slot always assigns 11. Only the kernel knows
which reservation backs it.

For this Stage 0 byte call, put 1 in RAX, the handle in RCX and the byte
(0 through 255) in RDX. Zero the upper bits. Execute `int 81h`. The CPU
saves the following instruction address. Process returns 0 in RAX for a
successful append or 1 for failure. The other general registers and saved
flags are preserved. No program address is passed. See the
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

With two writers the count at offset 32 is 2. The second grant begins
at byte 64, immediately after the first. Both grant write access alone.

| Purpose | Role | Offset of handle in MDLP | Current local handle |
| --- | --- | --- | --- |
| Output | 2 | 52 | 11 |
| Diagnostics | 3 | 68 | 12 |

The [MIX example](../../tools/program.py) expects this exact pair. It
checks RDX before reading the second entry, then saves the two handles in
ESI and EDI. For each byte it copies one handle into ECX. That zeroes
the upper half of RCX on x86-64, so the same `int 81h` write call works
for either destination. The program never needs a buffer name.

A missing stream has no grant. MIX exits 1 if the record is too short.
A call with an absent or unknown handle returns 1 and writes nothing.
A full buffer also returns 1, keeps its existing bytes and refuses further
writes. The other writer can still accept bytes. For example, a tool
that runs out of output space can still explain the error in LOG.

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
contains all three binary bytes. Both results remain `INCOMPLETE` because
the run had a failed write. Even an exit status of zero cannot undo it.

A fault, nonzero exit or ABORT also leaves both prefixes available to
`EXAM` and `DUMP`. BREAK keeps the image and both writers in use until
the program finishes or the operator aborts it.

## Operator examples

Run `python3 -B tools/program.py [directory]` to write `HELLO.EXE`, `MIX.EXE`,
`SPIN.EXE` and `EXIT.EXE`. SPIN increments RAX forever without changing RSP. EXIT requests
status 42 through the initial Stage 0 `int 0x80` exit stub. These examples
exercise the envelope and are not a general compiler or linker output claim.

Follow [the operator example](../README.md#run-an-uploaded-program).
The [guest checks](../../tools/check_program_image.py) upload valid and malformed
images, inspect user mappings and the launch record, interrupt the same
program twice and verify that a stale or unsafe continuation is refused.
