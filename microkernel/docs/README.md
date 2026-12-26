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
| Check the handoff and call [`account_board`](../../hal/q35.c) | Verify the armed image, [discover the PCIe window](../../hal/docs/README.md#where-the-pcie-window-came-from) reconcile the final map with installed RAM and [validate the console and reset path](../../hal/docs/README.md#which-port-can-arm-the-monitor). |
| `contain_devices` | Stop the inherited disk controller and check the optional VGA window while the firmware map is active. |
| `prove_dma` | [Check device permissions](../../hal/docs/dma.md) on a fresh admin queue and stop the controller again. |
| `protect_image` | Map the image, interrupt controllers and any [validated framebuffer](../../hal/docs/README.md#which-video-pages-are-safe). |
| `route_console` | Route COM1 and, with firmware support, a mapped display and a responding keyboard, [PS/2 input](../../hal/docs/README.md#how-the-keyboard-wakes-the-cpu) to the waiting CPU. |
| `monitor` | Hand the developer the console. The static `state` object holds the evidence for `STATUS`. |

## Follow a Process result

[Process](../process.c) owns one Stage 0 slot. On `RUN`, the Monitor checks
the uploaded image and pins the named buffers. Process copies the code
and writes only the supplied [stream grants](../../monitor/docs/program.md#choosing-streams)
into the read-only launch page. It keeps the buffer identities, source
cursor and two independent writer records private.

Follow one trip through `execute`. Process supplies an entry offset and the
launch record length. [The CPU port](../../hal/x86_64/execution.c) prepares
its private frame. The HAL maps the pages. Each [`cpu_step`](../../hal/execution.h)
returns one [CPU event](../../hal/GLOSSARY.md).

| Event | What Process does next |
| --- | --- |
| Call | Check the operation, handle and bounds before moving any bytes. Give the answer to the CPU port before checking BREAK. |
| Preemption | Decide whether to run again, suspend an upload or finish a bounded test. The port checks whether the saved state is safe to restore. |
| Exit | Keep all 64 bits of the status, including a failure whose low 32 bits are zero. |
| Fault | Report an address only when the CPU supplied one. A fault at zero has an address. |

A BREAK can arrive during a write. The port already saved the next
instruction and encoded the confirmed byte count, so `CONT` cannot repeat
that write. Suspension removes the user mappings but keeps the launch
page, stack, grants, cursor and pins. `REGS` sees a diagnostic copy.
Process checks the slot, machine readiness and CPU safety again on
`CONT`. An unsafe stop stays inspectable until `ABORT` clears the slot.
A refused launch leaves it alone.

On completion Process copies each writer's failure flag before clearing
the slot. The Monitor decides [which results are complete](../../monitor/docs/program.md#which-result-can-another-tool-use).
A complete log can explain a nonzero exit that makes the output unusable.

The NVMe driver cannot be continued at the prompt. Process removes its
user mapping, then asks the HAL to stop the controller and revoke DMA.
Failed retirement stops the machine. Only a successful exit after
retirement can supply a report. The Monitor checks the firmware boot
identity before showing disk bytes.

Run `make test-process` to feed [scripted events](../tests/test_process.c)
through the same Process and buffer code on the host. Run `make portable`
to compile Process for both CPUs. On Q35, `make native` exercises
[the real entry path](../../hal/docs/user.md), [interrupted writes](../../tools/check_streams.py)
and [driver retirement](../../tools/check_storage.py).

## Read a line of MAP

A **frame** is one physical chunk of RAM. A **page** is the corresponding
unit of address translation. Both are 4 KiB here. Firmware groups consecutive
frames into descriptors. `memory_account` reads one descriptor at a time from the
[handoff record](../../boot/stage0.h). It advances by the spacing firmware
reported, which can exceed the part of the descriptor we understand.

[Q35 board discovery](../../hal/q35/discovery.c) supplies the RAM banks,
holes and external apertures. The 96 pages between `A0000` and `100000`
are a strict hole. They stay charged, and any firmware descriptor that
covers them is rejected. PCI configuration space and flash sit outside RAM.

Device-tree reservations can cover RAM that firmware omits, lists as
conventional or already retains. The board supplies them in address order.
Each reservation must be page-aligned, fit within one RAM bank and avoid
the loaded image, strict holes and other reservations.
[Startup accounting](../memory.c) charges reserved pages before walking
the firmware map. When a descriptor overlaps a reservation, the overlapping
pages have already been counted and stay retained.

Accounting adds bank lengths to check 128 MiB and verifies disjoint
firmware ranges and complete bank coverage before publishing the ledger.
Only loader-owned bytes overlapping the actual image count as image
pages. This includes the entire handoff, so the map buffer is never
counted twice.

Use `make test-memory` to repeat the [host cases](../tests/test_memory.c)
at zero, at 4 GiB and across separated banks, including reservations that
cross firmware descriptor boundaries. Compare `MAP` and `STATUS` on the
same guest. The ledger's free, image and retained page counts must sum to
32,768. Boot-services exit alone releases no page for reuse here.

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
See the [measured frame totals](../../boot/docs/first-boot.md).

## Who owns the process?

[process.c](../process.c) owns one context. The monitor borrows that slot
for an uploaded program, a built-in test or the [separately built NVMe
driver](../../driver/docs/README.md). Each launch starts with a fresh
register frame, a private stack and a read-only launch record. On a timer
tick the [HAL](../../hal/docs/user.md) returns control to the kernel.
A suspended program keeps its pages and buffer reservation. An exit,
fault or ABORT releases the slot. The driver always finishes teardown
before the next launch and can never be continued from the prompt.

## Private object kinds

[object_kind.h](../object_kind.h) assigns zero to an invalid kind and one
to a monitor buffer. Add kinds as the kernel needs to distinguish them.

Keep these numbers inside the kernel. A buffer name selects storage for
the operator. A launched program receives a stream grant. The grant supplies
authority and its launch role identifies input, output or diagnostics.
The Executive uses uniform type identifiers for object types. All three
interfaces keep the kernel enum private.

## Where startup can stop

- **`unarmed or invalid handoff`** means the loader and kernel disagree on
  the record or the temporary boot did not arm the console.
- **`Q35 PCIEXBAR`**, **`Q35 reservations`** and **`Q35 ACPI/MCFG`**
  identify the decoder, the firmware reservations and the ACPI tables
  respectively. [Trace the checks](../../hal/docs/README.md#where-the-pcie-window-came-from).
- **`memory map`** means a range was empty, overlapping,
  misaligned or too large for the address calculation. It also covers
  incomplete RAM coverage, invalid apertures and missing loader ownership.
- **`unsupported PCI device`** comes from [q35.c](../../hal/q35.c).
  One boot in `make test` deliberately adds a USB controller.
- **`VT-d`** errors mean the remapping unit is absent, unsuitable or
  failed to acknowledge a change. **`DMA`** errors mean the transfer
  checks or invalidation failed. See the [negative boots](../../tools/docs/README.md#how-to-check-dma-isolation).

A native `STOP` followed by reset differs from the controlled error returned
by [`TEST FAIL`](../../monitor/docs/README.md#why-the-failure-is-useful).
Only the latter leaves a working prompt.

Next, [follow a machine operation through the HAL](../../hal/docs/README.md).
