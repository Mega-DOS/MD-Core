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
`RDX = 48`, with the initial stack top at `0x40006000`. The image base page is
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

## Operator examples

Run `python3 -B tools/program.py [directory]` to write `SPIN.EXE` and
`EXIT.EXE`. SPIN increments RAX forever without changing RSP. EXIT requests
status 42 through the initial Stage 0 `int 0x80` exit stub. These examples
exercise the envelope and are not a general compiler or linker output claim.

Follow [the operator example](../README.md#run-an-uploaded-program).
The [guest checks](../../tools/check_program_image.py) upload valid and malformed
images, inspect user mappings and the launch record, interrupt the same
program twice and verify that a stale or unsafe continuation is refused.
