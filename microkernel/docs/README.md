# Read the startup checklist

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

[Context map](../../CONTEXT-MAP.md) · [Previous · Leaving firmware](../../boot/docs/README.md)

## Who is in charge now?

Open [start.c](../start.c) at `kernel_entry`. The CPU is executing privileged
code on our own stack. The firmware has given up control, but its address
translations still work and its disk controller may still be active.

Read this function from top to bottom. The kernel decides the order.
The [HAL](../../hal/docs/README.md) carries out the processor and device
operations. A failure such as an unknown device prevents the later calls.

| Step | What this makes possible |
| --- | --- |
| `serial_init` | Report a fatal error by polling the serial port before interrupts work. |
| `install_exceptions` | Give the CPU a known place to go if an instruction faults. |
| Check the handoff and call `account` | Establish which image we received, whether the monitor is armed and how the memory totals fit together. |
| `contain_devices` | Stop the inherited disk controller and check the optional VGA window while the firmware map is active. |
| `prove_dma` | [Check device permissions](../../hal/docs/dma.md) on a fresh admin queue and stop the controller again. |
| `protect_image` | Map the image, interrupt controllers and any [validated framebuffer](../../hal/docs/README.md#which-video-pages-are-safe). |
| `route_console` | Route COM1 and, with a mapped display and a responding keyboard, [PS/2 input](../../hal/docs/README.md#how-the-keyboard-wakes-the-cpu) to the waiting CPU. |
| `monitor` | Hand the developer the console. The static `state` object holds the evidence for `STATUS`. |

## Follow a Process result

[Process](../process.c) owns one Stage 0 slot. On an uploaded `RUN`, the
Monitor validates a complete buffer and Process copies the staged bytes into
its own code page. The [HAL](../../hal/docs/user.md) maps the page read-only
and executable before entering ring 3. The live CPU frame and code page are
private to HAL and Process.

For [a launch with streams](../../monitor/docs/program.md#choosing-streams),
`bind_streams` puts only the supplied grants on the read-only launch page.
Process keeps a private source cursor and two writer records. Each writer
has its own buffer identity and failure flag. The program knows only its
local handles. `stream_call` checks the operation and handle on each trap.

A counted read or write fits in registers. `int 81h` saves the next
instruction. Process records the status in RAX, the count in R8 and any
read bytes in RDX before testing for BREAK. The original one-byte write
preserves R8. A suspended slot retains its cursor, both writer records
and the launch page. The [lifetime checks](../../tools/check_streams.py)
interrupt the same producer twice between writes.

A terminal result copies both failure flags before Process clears its
bindings and launch entries. The Monitor decides [which results are
complete](../../monitor/docs/program.md#which-result-can-another-tool-use).
For example, a good diagnostic log can explain a nonzero exit even though
the output is unsuitable for another tool.

A timer, exit or fault returns to Process first. Process copies selected
registers and fault facts into a value result, then clears the private frame
on a terminal return. A BREAK during an uploaded `RUN` leaves the frame and
stack in the slot; `REGS` gets a read-only snapshot, and `CONT` checks that
frame again before resuming it. An unsafe frame stays inspectable until
`ABORT`, which clears its private frame and diagnostic data. Built-in tests
finish or fault at the prompt and do not leave a suspended slot. A refused
`RUN` never changes an existing suspended frame. The Monitor keeps the
named buffer pinned until the run ends or is aborted.

The built-in NVMe driver uses the same result path. Process disconnects its
user mapping, then HAL stops the controller and revokes DMA access. Only a
successful driver exit after that retirement carries a data pointer to the
Monitor. The Monitor separately checks the firmware boot identity before
showing disk bytes. If HAL cannot prove safe retirement, it stops the machine
instead of returning a result. [The Q35 checks](../../tools/check_storage.py)
observe the live grants and the retired controller independently.

## Read a line of MAP

A **frame** is one physical chunk of RAM. A **page** is the corresponding
unit of address translation. Both are 4 KiB here. Firmware groups consecutive
frames into descriptors. `account` reads one descriptor at a time from the
[handoff record](../../boot/stage0.h). It advances by the spacing firmware
reported, which can exceed the part of the descriptor we understand.

For example, the first run included this line in `MAP`.

```text
1  100000  31  F
```

All four fields are hexadecimal. Type 1 means loader code. The base is
`0x100000` and the length is `0x31` frames. That is **49 frames**, or
196 KiB, ending just before `0x131000`. The last field holds firmware
attributes. The HAL decides native permissions separately. Compare the
decimal image count in `STATUS` on the same boot.

Why is the image in RAM larger than the EFI file? The linker reserves
space for data that starts at zero. The file describes how much to clear
without storing every zero. The stacks, their guard slots, the saved map
and the page tables all count toward the image. So does the monitor's
[2 MiB buffer pool](../../monitor/docs/README.md#follow-a-named-buffer).
Creating a buffer changes how much of that pool is free. The conventional
RAM snapshot from firmware stays the same. Count each page only once.
See the [measured frame totals](../../boot/README.md#first-serial-run).

## Who owns the process?

[process.c](../process.c) owns one context. The monitor borrows that slot
for an uploaded program, a built-in test or the [separately built NVMe
driver](../../driver/docs/README.md). Each launch starts with a fresh
register frame, a private stack and a read-only launch record. On a timer
tick the [HAL](../../hal/docs/user.md) returns control to the kernel.
A suspended program keeps its pages and buffer reservation. An exit,
fault or ABORT releases the slot. The driver always finishes teardown
before the next launch and can never be continued from the prompt.

## Where startup can stop

- **`unarmed or invalid handoff`** means the loader and kernel disagree on
  the record or the temporary boot did not arm the console.
- **`memory map`** means a range was empty, out of order, overlapping,
  misaligned or too large for the address calculation.
- **`image ownership`** or **`image coverage`** means the kernel cannot
  account for all image frames as loader storage.
- **`unsupported PCI device`** comes from [q35.c](../../hal/q35.c).
  The second boot in `make test` deliberately adds a USB controller.
- **`VT-d`** errors mean the remapping unit is absent, unsuitable or
  failed to acknowledge a change. **`DMA`** errors mean the transfer
  checks or invalidation failed. See the [negative boots](../../tools/docs/README.md#how-to-check-dma-isolation).

A native `STOP` followed by reset differs from the controlled error returned
by [`TEST FAIL`](../../monitor/docs/README.md#why-the-failure-is-useful).
Only the latter leaves a working prompt.

Next, [follow a machine operation through the HAL](../../hal/docs/README.md).
