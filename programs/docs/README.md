# Copy a binary file in guest RAM

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

[Operator guide](../../monitor/docs/operator.md#run-an-uploaded-program) · [Program calls](../../monitor/docs/program.md#counted-raw-transfers) · [Context map](../../CONTEXT-MAP.md)

Run `make programs` in MD-Core, then `make run`. The first command builds
ordinary PE32+ programs on the host. The second boots a fresh machine.
Use the host terminal for this session. Only commands beginning with
a colon ask the host to handle files.

```text
create copy 4K
:load copy .build/copy.exe
create count 4K
:load count .build/count.exe
create source 64
put source 000D0A1AFF
create dest 5
create log 32
run copy source dest log
create next 5
run copy dest next
create length 8
run count next length
exam next 0
exam length 0
buffers
:save next .build/roundtrip.bin
```

Expect three exits with status 0. The first copy fills `dest` exactly.
The second reads that result directly, with diagnostics omitted.
`next` holds the five original octets, including CR, LF and a final
`FF`. The length buffer contains one byte, hex `35`, the digit **5**.
The log is complete with zero bytes. Use a fresh filename for each export.

## See a short write

Continue in the same session.

```text
create small 4
create notes 32
run copy source small notes
exam notes 0
run count small
:dump small .build/partial
:save notes .build/copy.log
```

The monitor reports `Output incomplete` and exit 2. The log says
`copy output full` followed by CR LF. It can be saved because the program
exited normally and wrote the whole message. The monitor refuses to
start the reader on `small`. The dump contains `00 0D 0A 1A` and the host
adds `.incomplete` to its name. The source is ready for another attempt.

[copy.c](../copy.c) exits 1 for a missing input or output and 2 for a
transfer failure. With a diagnostic grant it explains the error there.
A complete copy needs no log. [count.c](../count.c) can also consume a
source without writing a result. `run count source` should exit 0.

## From C to the first instruction

[The host builder](../../tools/build_programs.py) cross-compiles each tool
and test fixture separately. It checks the C call graph and stack frames,
links the code and constants at the guest's fixed address, then verifies
a single read-execute page with no dependencies. It wraps that page in
the same [PE envelope](../../tools/program.py) as the assembly examples.
None of these tools is built into the monitor.

[The entry stub](../start.S) receives the read-only launch record in RCX
and its byte length in RDX. It reserves 32 bytes for four x64 argument
slots. The call to `program_main` pushes another eight bytes. Both count
toward the 4 KiB stack allowance. On return the stub exits through
`int 80h` with the result in RAX.

[streams.h](../streams.h) checks the record and finds each grant by role.
The tools choose raw transfers explicitly. They use up to eight bytes
per call and never pass an address across the trap. A final short read
still contains data. Only a subsequent positive read can confirm EOF.
The writer advances by the confirmed count, stops on error or zero
progress and never repeats an uncertain transfer.

## Exercise the failure paths

Run `make native` for the [COM1 and QMP checks](../../tools/check_streams.py).

- [probe](../tests/probe.c) checks permissions, zero requests, each octet and repeated EOF.
- [producer](../tests/producer.c) checks the counts for `00 80 FF` and `Run`. Its optional three-byte plan selects exit 0, exit 7, a fault or empty transfers with ASCII `0`, `7`, `F` or `E`. The next two binary bytes give the expected output and log counts for nonempty writes. See `.build/completion.log` for the replies and compared bytes.
- [pause](../tests/pause.c) reports two progress messages, converts three eight-byte groups of uppercase ASCII to lowercase and makes frequent zero-length calls between groups. QMP waits for the first and second prefixes in RAM before sending BREAK. The tests compare keyboard and COM1 replies in `.build/streams-2.png` and `.build/streams-6.png`.
- The same checks interrupt the standalone `copy` during a larger transfer. The stop position can vary. After `abort` the dump must match exactly the prefix reported by `buffers`. After `cont` the export must match the entire source.

## What the guest reported

On disposable x86-64 Q35 with 128 MiB, QEMU 10.0.12 and OVMF, the
three-byte artifact and two-byte log case produced this COM1 exchange.

```text
*RUN PRODUCER PLAN BIN LOG
Running
Diagnostics incomplete
User CS 33  exit 0
*
```

The host compared `00 80 FF` from `save` and `52 75` from `dump`.
With the capacities reversed, the monitor printed `Output incomplete`
instead. The host retrieved `00 80` by dump and `52 75 6E` by save. In
each case `count` read the complete result and the monitor rejected
the other before starting the program.

With Apple Clang 21.0.0 (clang-2100.5.3.3) and Zig 0.14.1's lld-link,
two builds of `copy.exe` matched byte for byte. The image occupied 1,536
bytes, including 688 bytes of code and constants before padding. The
build charged 136 bytes against the 4 KiB stack. These measurements cover
the cross-built tool and emulated guest only.
