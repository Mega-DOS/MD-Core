# Machine monitor serial protocol

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

**Stage 0.** Use COM1 to operate the [machine monitor](README.md) and move artifacts between host files and [named RAM buffers](README.md#try-a-named-buffer). The [operator guide](README.md#transfer-host-files) explains the colon commands. Only the native verbs below cross the wire.

## Connect to the monitor

Use a private, eight-bit clean, bidirectional stream. Disable host echo, newline conversion and software flow control. All 256 byte values can occur in a payload. Protect the host end as a [developer console](README.md#who-can-enter).

For automated QEMU runs, use `-chardev stdio,id=com1,signal=off,mux=off -serial chardev:com1`. On a separate private QMP connection, negotiate capabilities and use `chardev-send-break` with `id` set to `com1`. Confirm delivery at the guest. For an interactive QEMU multiplexer, focus COM1 and type Ctrl-A then `b` for BREAK. Double Ctrl-A to send one literal `01` through that multiplexer. Quoting ends at the host. See the [Q35 interrupt experiment](https://github.com/Mega-DOS/MD-Design/blob/main/research/serial-break.md).

Wait for the native banner and `*` prompt. They follow successful handoff, protected mappings, exception setup and device containment. The banner identifies the monitor version, architecture, available memory, console and BREAK status. Firmware output alone establishes none of these.

## Command mode

COM1 shares the [monitor session](README.md#use-the-keyboard) with the
local keyboard. Expect ordinary replies and prompts from either input.
The monitor never echoes command lines onto COM1. Each device keeps its
own draft. When automating a command sequence, keep the keyboard idle
until the exchange finishes. Binary frames travel only on COM1.

Commands and flat buffer names use case-insensitive ASCII. Addresses and memory values default to hexadecimal. Buffer capacities use decimal bytes with optional `K` (1,024) or `M` (1,048,576) multipliers. Check arithmetic before allocation. A wire length has no suffix.

| Command | Meaning |
| --- | --- |
| `HELP` | List operations currently available. Explain a missing prerequisite at the prompt. |
| `CREATE SOURCE 64K` | Reserve 65,536 bytes of RAM for a new empty buffer. No automatic growth or replacement. |
| `BUFFERS` | Show name, actual byte length, capacity and state. A complete zero-byte artifact differs from an empty slot. |
| `DROP SOURCE` | Release a buffer with no outstanding users. A suspended test still counts as a user. |
| `put SOURCE 41 42` | Store complete byte pairs in an empty buffer. The compact form `4142` gives the same bytes. Use `-` for zero bytes. |
| `PEEK SOURCE 1` | Read one produced byte by hexadecimal offset. |
| `EXAM SOURCE 0` | Display up to 64 produced bytes in hex and ASCII from the specified offset. |
| `place SOURCE [address]` | Copy a complete nonempty source into physical scratch at the base or a hexadecimal origin. Report inclusive bounds and decimal byte count. |
| `go address` | [Surrender the guest](README.md#give-up-the-machine). End with a single CR. Successful transfer produces no monitor reply or prompt. Treat all later bytes as raw output. |
| `EXAM address` | Display up to 64 bytes in the physical scratch range from `STATUS`. |
| `LOAD SOURCE` | Host sends one artifact into an empty reserved buffer. Publish only after verification. |
| `SAVE OBJECT` | Monitor sends exactly the recorded bytes of a complete artifact. Reject empty, in-use or incomplete buffers. |
| `DUMP OBJECT` | Monitor sends the produced bytes of an incomplete result for diagnosis. Keep the result marked incomplete at both ends. |

An [`EXAM` reply](README.md#examine-memory) can contain literal stars.
Recognize the prompt at the beginning of a line. An empty command receives
a bare star. Binary transfers always follow the counted protocol below.

The monitor owns each buffer until `DROP` or reset. Neither export releases it. Never send unused capacity. Keep tool diagnostics on a separate stream. A short or failed output write, fault, cancellation or failed producer exit prevents completion even if some bytes are useful.

Use [`RUN`, `CONT`, `ABORT` and `GO`](GLOSSARY.md) for execution control. BREAK during supervised execution suspends the test with its grants and buffers intact. `CONT` requires a safely restorable context. `ABORT` ends that test. A privileged `GO` target can disable all further interaction.

## Begin one transfer

The operator selects the direction, buffer and purpose before binary mode. Admit one transfer at a time. Check the buffer state and reserve its use first. If admission fails, explain the error and stay at the prompt. Never stream data speculatively into a command interpreter.

**Line convention.** End command and reply lines with CR LF. On success send exactly one of the following reply lines before the frame. Suppress command echo during automated transactions. Do not send an intervening prompt.

| Host command | Monitor reply | Frame sender | Host destination |
| --- | --- | --- | --- |
| `LOAD SOURCE` | `READY LOAD` | Host | None |
| `SAVE OBJECT` | `READY SAVE` | Monitor | Completed artifact after verification |
| `DUMP OBJECT` | `INCOMPLETE DUMP` | Monitor | Diagnostic output only |

With the optional third word `FRAMES`, append the same word to the reply before CR LF. For example, `DUMP CUT FRAMES` requires `INCOMPLETE DUMP FRAMES`. Both sides then use [multiple frames](#multiple-frames).

Match the reply to the outstanding command. Never search arbitrary text for a frame start. Reject a missing or mismatched reply. A bare frame carries no name or completion status. Keep the diagnostic designation with the host copy even when its CRC is correct. An automated build accepts an export only in a successful `SAVE` transaction.

## Binary frame

Without `FRAMES`, one frame carries the entire result. Spaces in the diagram separate fields on this page only. Control codes and example bytes are hexadecimal.

```text
SOH  size  STX  payload  ETX  CRC-32  EOT
```

| Field | Bytes | Rule |
| --- | --- | --- |
| SOH | `01` | First byte of the frame |
| size | ASCII `30`–`39` | One or more decimal digits counting only the payload bytes. No signs or whitespace. |
| STX | `02` | End of size field |
| payload | Exactly size bytes | Raw bytes, no escaping, padding or terminator |
| ETX | `03` | Required at the next position after the counted bytes |
| CRC-32 | Eight uppercase ASCII hexadecimal digits | Most significant digit first, including leading zeros |
| EOT | `04` | Final byte. No trailing newline. |

Accumulate size against the receiver’s capacity. For a new digit `d` and limit `L`, reject if `d > L` or the current value exceeds `(L - d) / 10` using integer division. Only then multiply by ten and add. Do not allocate from an unchecked wire length. Stream the CRC as the bytes arrive.

Every payload byte is data, including NUL, line endings, `*`, control codes and apparent commands. The ASCII separators FS, GS, RS and US (`1C`–`1F`) have structural meaning only **outside** a frame in a `FRAMES` transaction. Keep prompts, echo, diagnostics and the local text mirror out of binary traffic.

### CRC and examples

Use CRC-32/ISO-HDLC. Start with `FFFFFFFF`, process bits least significant first with reflected polynomial `EDB88320`, then XOR with `FFFFFFFF`. Cover the exact transmitted size digits, STX and all payload bytes. Exclude SOH, ETX, the checksum field and EOT. The standard check input `123456789` alone gives `CBF43926`.

**Ten-byte payload.** The digits `31 30` mean decimal ten. The embedded ETX and EOT are data. The checksum is `977A2CF0`.

```text
01 31 30 02 00 01 02 03 04 1C 1D 1E 1F FF 03 39 37 37 41 32 43 46 30 04
```

**Zero-byte payload.** The checksum covers `30 02` and gives `70914520`.

```text
01 30 02 03 37 30 39 31 34 35 32 30 04
```

### One round trip

Start with an empty `SOURCE` buffer of at least ten bytes. The frame in each direction is the complete 24-byte sequence in the ten-byte example. The sender waits for the reply before starting the next step.

| Host sends | Monitor sends | Result |
| --- | --- | --- |
| `LOAD SOURCE` and CR LF | `READY LOAD` and CR LF | The monitor reserves the destination. |
| Ten-byte example frame | `06` then the prompt | `SOURCE` now contains ten bytes. |
| `SAVE SOURCE` and CR LF | `READY SAVE` and CR LF, immediately followed by the example frame | The host compares the payload with its original ten bytes. |
| `06` | Fresh prompt | The monitor retains `SOURCE`. |

Repeat with the same ten bytes left by a failed producer. `SAVE` must refuse before sending any frame. A separate `DUMP` must identify the incomplete result before sending those bytes.

## Multiple frames

`FRAMES` groups a sequence of ordinary frames into one file. The sender
waits for ACK (`06`) after the header, after each record and after the
trailer. An earlier ACK allows the next part to start. Only the final ACK
accepts the artifact for the selected purpose. The monitor then prompts.

| Part | Wire order | Receiver check |
| --- | --- | --- |
| File header | `FS total GS` | Total decimal payload bytes fit the reservation or host limit. |
| Each record | `RS index US` then one complete binary frame | Decimal index starts at 0 and increases by one. Size must be the smaller of 4,096 and the remaining byte count. Verify the frame CRC. |
| File trailer | `GS CRC-32 FS` | Eight uppercase hex digits must match the CRC of the concatenated payloads alone, in order. |

FS (`1C`) brackets the file. GS (`1D`) separates the group of records from
the header and trailer. RS (`1E`) starts a record. US (`1F`) separates its
index from SOH. Send unsigned decimal digits without padding. The same
CRC-32/ISO-HDLC algorithm applies at both levels. A file of 4,096 bytes
has exactly one record. An empty file has no records and checksum
`00000000`. Any missing or repeated index, short interior frame, excess
data in place of the trailer or checksum mismatch fails the transfer.

For the ten-byte example above the complete exchange after the ready
line is shown below. The sender waits for each reply. The middle row
contains the original 24-byte frame unchanged, including all four
literal separators inside the counted payload.

| Sender bytes in hex | Receiver reply |
| --- | --- |
| `1C 31 30 1D` | `06` |
| `1E 30 1F 01 31 30 02 00 01 02 03 04 1C 1D 1E 1F FF 03 39 37 37 41 32 43 46 30 04` | `06` |
| `1D 45 44 32 45 42 39 36 42 1C` | `06` |

The inner checksum is `977A2CF0` because it includes the size and STX.
The outer checksum is `ED2EB96B` for the ten file bytes. A 4 KiB record
limit bounds the amount in flight even when the file fills the 2 MiB pool.

## Finish or retry

For a single frame the receiver sends one ACK (`06`) after verifying the entire frame and accepting the bytes for the selected purpose. A successful `DUMP` acknowledges faithful extraction only. On rejection send NAK (`15`) when possible. Release the transfer’s temporary use of the buffer. Keep the source unchanged. Never expose an incomplete upload as completed input.

On a clean ACK the monitor returns to the prompt. A retry always starts a new transaction from byte zero. A NAK cannot establish that the stream is clear. On rejection or uncertainty, recover the connection first. If an ACK may have been lost, inspect `BUFFERS` or the host destination before retrying. A completed result must survive a duplicate attempt.

## Abort and resynchronize

BREAK is a [serial line condition](../hal/GLOSSARY.md), independent of every byte value. During a transfer it aborts the attempt. An actual NUL never does. BREAK can overtake buffered data. On BREAK, truncation, bad framing, timeout, overrun or uncertain completion, keep the command interpreter closed.

1. Stop the sender. Both peers discard partial framing state and clear pending traffic in both directions. Keep all arriving bytes away from command dispatch, even an apparent ENQ, ACK or `GO` line.
2. Establish that old data cannot still arrive. An idle interval, one empty UART FIFO or a successful QMP reply cannot establish this. If either end cannot guarantee it, reset the connection and discard old queues. Stay closed if a clean connection cannot be established.
3. Only on that clean connection does the host send ENQ (`05`). The monitor replies with ACK (`06`) and a fresh `*` prompt. The host waits for both before sending a command. Unexpected bytes or a failed exchange restart recovery.

The sync ACK reports readiness only. It cannot complete an earlier transfer. A link reset must clear transport queues without trusting any queued command. On this Q35 fixture, the [adapter](../tools/docs/README.md#how-to-replace-a-broken-connection) replaces the COM1 backend through private QMP and signals the [HAL](../hal/docs/README.md#why-a-fifo-flush-isnt-enough) outside the data stream. Neither a repeated BREAK nor a byte pattern can announce that replacement. The guest has no transfer timer. If the sender stalls partway through a frame, the operator or host must interrupt it with BREAK. A timeout alone cannot reopen command mode.

## Check the examples

From the MD-Core root, run `python3 -B monitor/tests/test_serial_protocol.py`. The [host checks](tests/test_serial_protocol.py) read both frames above, independently verify their CRCs and reject single-bit changes. They also exercise all byte values, short capacity, malformed sizes and truncation. The [guest buffer checks](../tools/check_buffers.py) exercise reservation and release. Run `make test-transfer` to interrupt the receiver at every field and [verify the file trace](../tools/test_artifacts.py). Run `make recovery` to [break and reconnect COM1](../tools/check_recovery.py) on a live guest. Run `make artifacts` for the [file round trip and diagnostic checks](../tools/check_artifacts.py).
