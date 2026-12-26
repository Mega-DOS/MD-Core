# Billy Gets the Computer

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

Type 18 bytes into the [machine monitor](../README.md). Give them the CPU
and watch the guest print `BILLY`. In the next guest, change one byte in
RAM and watch it print `SILLY`. The entire program fits on one command
line. You need no guest compiler, executable upload or disk write.

**Use only a disposable Q35 guest.** Start each run with
[`make run`](../../README.md#run-the-monitor). Wait for `*`, type
`status` and read the **Physical scratch** range. The captures below use
`36E000-36EFFF`. Substitute your own addresses. All addresses and byte
values are hexadecimal. Buffer sizes and lengths are decimal.

**Enter on `go` gives up the machine.** Check your bytes first. Even a bad
address can end the session. The code runs in ring 0 and owes the monitor
no return. There is no confirmation, BREAK or promised recovery. The five
characters arrive without a newline or a prompt. Use the host's `:quit`
to end QEMU, then `make run` to restart.

## First guest · type and try again

The first `put` deliberately ends in `fg`. Look for `Expected hex byte
pairs`, then check that `buffers` still reports length 0, capacity 32 and
`EMPTY`. The corrected line ends in `f4` and fits in 62 of the editor's
79 columns. `exam test 0` starts at buffer offset zero. `place test`
defaults to the scratch base and prints an inclusive range. Use the first
address for both the physical `exam` and `go`. The physical view extends
past the last instruction because it shows 64 bytes of RAM.

**Host input**

```text
status
create test 32
put test 66 ba f8 03 b0 42 ee b0 49 ee b0 4c ee ee b0 59 ee fg
buffers
put test 66 ba f8 03 b0 42 ee b0 49 ee b0 4c ee ee b0 59 ee f4
exam test 0
place test
exam 36e000
go 36e000
```

<details>
<summary>Guest COM1 from the native banner through the last monitor prompt</summary>

```text
MEGA-DOS MACHINE MONITOR 0.1  x86-64  79452 KiB conventional
4 KiB scratch  COM1  BREAK armed
*Q35  RAM pages 32768  conventional 19863  image 626  retained 12279
CR3 13B000  tables 8  stack 16384  COM1 IRQs 6
NVMe BAR 800000000  CC 460001 -> 0  PCI 7 -> 403
VT-d root 157000  requester 8  RAM mappings cleared
Identify MD0001  allowed write 123000
Outside buffer 124000  fault 80FFFF0500000008  4 KiB intact
After revoke   123000  fault 80FFFF0500000008  4 KiB intact
UEFI BootCurrent 2  image 100000  map entries 92
Physical scratch 36E000-36EFFF
Buffer RAM 2097152 / 2097152 bytes free in image (4 KiB pages)
*OK
*Expected hex byte pairs
*NAME                LENGTH  CAPACITY  STATE
TEST                     0        32  EMPTY
Buffer RAM 2093056 / 2097152 bytes free in image (4 KiB pages)
*OK
*00000000  66 BA F8 03 B0 42 EE B0  49 EE B0 4C EE EE B0 59  |f....B..I..L...Y|
00000010  EE F4                                             |..              |
*Placed 36E000-36E011  18 bytes
*0036E000  66 BA F8 03 B0 42 EE B0  49 EE B0 4C EE EE B0 59  |f....B..I..L...Y|
0036E010  EE F4 00 00 00 00 00 00  00 00 00 00 00 00 00 00  |................|
0036E020  00 00 00 00 00 00 00 00  00 00 00 00 00 00 00 00  |................|
0036E030  00 00 00 00 00 00 00 00  00 00 00 00 00 00 00 00  |................|
*
```

</details>

**Payload alone on COM1** — `BILLY` (42 49 4C 4C 59 hex).

## Second guest · change the first letter

Start fresh and obtain the base again. Add hex `80` for the origin. This
time the corrected `put` takes only 45 columns. Check the physical bytes,
then add five to the origin to reach the first letter. `poke` changes
`42` to `53`. The next two examinations should show `53` in scratch and
`42` in the named buffer. A second `place` would undo the patch.
Give `go` the **origin** so the CPU starts at the first instruction.

**Host input**

```text
status
create test 32
put test 66baf803b042eeb049eeb04ceeeeb059eefg
buffers
put test 66baf803b042eeb049eeb04ceeeeb059eef4
exam test 0
place test 36e080
exam 36e080
poke 36e085 53
exam 36e080
exam test 0
go 36e080
```

<details>
<summary>Guest COM1 from the native banner through the last monitor prompt</summary>

```text
MEGA-DOS MACHINE MONITOR 0.1  x86-64  79452 KiB conventional
4 KiB scratch  COM1  BREAK armed
*Q35  RAM pages 32768  conventional 19863  image 626  retained 12279
CR3 13B000  tables 8  stack 16384  COM1 IRQs 6
NVMe BAR 800000000  CC 460001 -> 0  PCI 7 -> 403
VT-d root 157000  requester 8  RAM mappings cleared
Identify MD0001  allowed write 123000
Outside buffer 124000  fault 80FFFF0500000008  4 KiB intact
After revoke   123000  fault 80FFFF0500000008  4 KiB intact
UEFI BootCurrent 2  image 100000  map entries 92
Physical scratch 36E000-36EFFF
Buffer RAM 2097152 / 2097152 bytes free in image (4 KiB pages)
*OK
*Expected hex byte pairs
*NAME                LENGTH  CAPACITY  STATE
TEST                     0        32  EMPTY
Buffer RAM 2093056 / 2097152 bytes free in image (4 KiB pages)
*OK
*00000000  66 BA F8 03 B0 42 EE B0  49 EE B0 4C EE EE B0 59  |f....B..I..L...Y|
00000010  EE F4                                             |..              |
*Placed 36E080-36E091  18 bytes
*0036E080  66 BA F8 03 B0 42 EE B0  49 EE B0 4C EE EE B0 59  |f....B..I..L...Y|
0036E090  EE F4 00 00 00 00 00 00  00 00 00 00 00 00 00 00  |................|
0036E0A0  00 00 00 00 00 00 00 00  00 00 00 00 00 00 00 00  |................|
0036E0B0  00 00 00 00 00 00 00 00  00 00 00 00 00 00 00 00  |................|
*Physical 36E085  53
*0036E080  66 BA F8 03 B0 53 EE B0  49 EE B0 4C EE EE B0 59  |f....S..I..L...Y|
0036E090  EE F4 00 00 00 00 00 00  00 00 00 00 00 00 00 00  |................|
0036E0A0  00 00 00 00 00 00 00 00  00 00 00 00 00 00 00 00  |................|
0036E0B0  00 00 00 00 00 00 00 00  00 00 00 00 00 00 00 00  |................|
*00000000  66 BA F8 03 B0 42 EE B0  49 EE B0 4C EE EE B0 59  |f....B..I..L...Y|
00000010  EE F4                                             |..              |
*
```

</details>

**Payload alone on COM1** — `SILLY` (53 49 4C 4C 59 hex).

## Read the program

The [handoff](../../hal/docs/README.md#what-go-leaves-running) leaves
COM1 configured with an empty transmit FIFO. These five bytes fit in
that queue on the pinned guest. Longer programs should check transmitter
readiness. DX selects the I/O port and AL carries one byte to it.

| Offset | Bytes | x86-64 instruction | Effect |
| --- | --- | --- | --- |
| `00` | `66 BA F8 03` | `mov dx, 0x03f8` | `66` selects a 16-bit operand. The low byte of the COM1 port comes first. |
| `04` | `B0 42` | `mov al, 0x42` | Load ASCII B. Changing the operand at offset `05` to `53` selects S. |
| `06` | `EE` | `out dx, al` | Send that first letter. |
| `07` | `B0 49` | `mov al, 0x49` | Load I. |
| `09` | `EE` | `out dx, al` | Send I. |
| `0A` | `B0 4C` | `mov al, 0x4c` | Load L. |
| `0C` | `EE` | `out dx, al` | Send L. |
| `0D` | `EE` | `out dx, al` | AL still holds L. Send it again. |
| `0E` | `B0 59` | `mov al, 0x59` | Load Y. |
| `10` | `EE` | `out dx, al` | Send Y. |
| `11` | `F4` | `hlt` | Halt with maskable interrupts disabled. RIP now points just past the program. |

## Reproduce the evidence

Run `make billy` for the focused [Q35 checks](../../tools/check_billy.py)
or `make test` for the full suite. The host starts a separate machine
for each example. It checks the complete displayed rows, reads physical
RAM through QMP and requires an empty COM1 input queue on the host before
sending `go`. It waits up to five seconds for exactly five output bytes
and checks the halted CPU, jump register, mappings and stopped devices.
It rejects trailing bytes or guest exit. The host then terminates QEMU.

| Run | Scratch bytes at transfer | Entry | Halted RIP | COM1 |
| --- | --- | --- | --- | --- |
| Automatic | `66 BA F8 03 B0 42 EE B0 49 EE B0 4C EE EE B0 59 EE F4` | `36E000` | `36E012` | `BILLY` |
| Patched | `66 BA F8 03 B0 53 EE B0 49 EE B0 4C EE EE B0 59 EE F4` | `36E080` | `36E092` | `SILLY` |

The captures above separate host input, guest replies and payload.
Line endings are normalized here. The monitor sends no command echo,
so each `*` is followed directly by the next reply. Under `.build/`,
each of `billy-auto` and `billy-patched` has three files. The suffix
`.host.txt` holds the bytes sent, including CR LF and the final single CR.
`.guest.txt` holds the native banner and replies through the last prompt.
`.payload.bin` holds only the five raw bytes received after `go`.

The recorded build used Apple Clang 21.0.0 (clang-2100.5.3.3) and LLD
19.1.7. The 67,584-byte EFI image had SHA-256
`75c3ffbc40cb20df2c7cdbf2f25046a3b96ddb2d39c9b14a27a5a529b91ac3f0`.
The [runner](../../tools/q35.py) prints hashes for the current image,
disk, OVMF and variable store. Addresses and interrupt counts can vary.

These runs used QEMU 10.0.12, `pc-q35-10.0`, TCG, one Nehalem x86-64
CPU, 128 MiB RAM, Intel VT-d, OVMF, a disposable NVMe snapshot and
serial only. QMP reported no disk reads during the exercise and no
writes or discards. This covers the raw-address part of
[07-AP](https://github.com/Mega-DOS/MD-Design/blob/5451a303d4868f66b2612000a5c56ba2c9e86317/docs/specs/07-microkernel-and-hal.md#acceptance-cases).
A replacement kernel and booting an operator-built disk require separate
demonstrations.

[Context map](../../CONTEXT-MAP.md)
