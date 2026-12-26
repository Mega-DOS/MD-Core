# What the HAL changes on the PC

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

[Context map](../../CONTEXT-MAP.md) · [Previous · Startup checklist](../../microkernel/docs/README.md)

## CPU and board responsibilities

The [build](../../tools/docs/README.md#select-the-cpu-and-board) binds
direct calls and native instructions before boot. The [x64 CPU](../x86_64/cpu.h)
owns the stack transition, exception frame, translation format, wait and
halt sequences, I/O instructions and ordering. The [Q35 board](../q35/board.h)
owns device addresses, PCI discovery, interrupt routes, DMA protection
and reset. The board supplies port numbers to the CPU helpers.

For one user slice the [Q35 timer](../q35/timer.c) starts a one-shot
countdown. The [CPU switch](../switch.S) saves execution state.
On return the board cancels the timer. Only a timer interrupt gets an
acknowledgement. The [UEFI adapter](../../boot/loader.c) has already
finished. The [NVMe protocol](../../driver/docs/README.md) still runs
in its own ring 3 program under a temporary binding.

## Before using the CPU

After setting up emergency output, [native startup](../x86_64/cpu.c)
asks CPUID which leaves exist. It checks basic leaf 1 and extended
leaves 80000001 and 80000008 before reading model-specific registers.
Without MSRs, APIC, PAE, long mode, NX, PAT, SYSENTER, SYSCALL, SSE2 or
CLFLUSH the CPU cannot run this port. The fast entry features matter
because we disable their inherited entry points before running a user.
SSE2 supplies the memory fence. A missing cache instruction stops here,
before any VT-d table publication.

The [checks](../x86_64/capabilities.h) admit four-level paging with
4 KiB pages. The inherited page attribute table must give ordinary pages
write-back memory and device pages uncached access through slots 0 and 3.
`REGS` shows leaf 1 and extended leaf 80000001 EDX in hex, then the
physical width and cache-line byte count in decimal. The CPU must already be in paged long mode. Five-level
paging, PCID tags and user control of segment bases are unsupported.
The [first switch](adr/0001-untagged-translations.md) enables NX and supervisor write protection and clears
global-page enable, flushing inherited global translations. Every root
load checks the active root and protection bits. With global pages and
tags off, the load retires the previous translations, including old
writable aliases. The process window remains at 1–2 GiB.

The CPU supplies a physical width of 32 to 52 bits. All RAM, firmware
tables and Q35 device ranges apart from BAR0 fit below 4 GiB on this
profile. The complete BAR and its temporary mappings must fit both the
CPU width and the first 39 address bits shared across roots. VT-d uses
three levels and all its own tables live inside the low image.
For cache maintenance, bits 15–8 of leaf 1 EBX count eight-byte units.
A nonzero power-of-two stride divides every aligned page. Each table
gets one flush per line followed by a fence for the batch.

## Where the PCIe window came from

Follow [account_board](../q35.c) after firmware exit. On this one-CPU
Q35 the configuration ports at `CF8/CFC` can read the host bridge
before we know any memory-mapped PCI address. The 64-bit
[PCIEXBAR](https://github.com/qemu/qemu/blob/v10.0.0/include/hw/pci-host/q35.h#L89-L101)
must enable 256 buses below the interrupt-controller area. Its base
comes from the active decoder. A reserved descriptor alone grants
no access.

The PC [fw_cfg ports](https://www.qemu.org/docs/master/specs/fw_cfg.html)
give us installed RAM separately. This fixture requires 128 MiB starting
at zero, a 96-page gap at `A0000` and the final 4 MiB below 4 GiB for
pflash. [Common accounting](../../microkernel/memory.c) checks exact
coverage including the gap, image and handoff. The board requires a
matching reserved ECAM descriptor and MMIO flash descriptor. It accepts
no extra apertures.

Under the inherited identity map, [discovery](../q35/discovery.c) reads
the EFI-supplied ACPI root, XSDT and up to 32 children. A header and then
the whole table must fit a retained ACPI reclaim or NVS descriptor.
Each table is checksummed and limited to 64 KiB. One MCFG must agree
with the decoder for segment zero, buses 0 through 255. We retain those
pages but drop their mappings on the CR3 switch. `STATUS` prints the saved
base and byte count in hexadecimal. Neither ACPI nor ECAM is needed to
print it.

Run `make test-discovery` for malformed inputs and the synthetic
`D0000000` placement. On pc-q35-10.0 with QEMU 10.0.12, COM1 reported
`PCIe ECAM E0000000  bytes 10000000` with the reference pair and
`PCIe ECAM B0000000  bytes 10000000` with UTM 5.0.9. Each matched the
inclusive range for `pcie-mmcfg-mmio` in QMP's `info mtree`. Each boot
accounted for 32,768 pages. [Repeat the boots](../../tools/docs/README.md#prepare-the-host)
and compare `MAP`, `STATUS` and `READ 1`.

## Where the CPU goes on a fault

Suppose the CPU touches an unmapped address. A page fault interrupts the
instruction. The CPU needs a handler address and a usable stack even if
the original stack was the problem. [protection.c](../protection.c) builds
three structures for this purpose.

| Structure | How the CPU uses it |
| --- | --- |
| Global descriptor table (GDT) | Select the kernel code and data segments and find the task state segment. |
| Task state segment (TSS) | Find independent stack tops in its interrupt stack table (IST). |
| Interrupt descriptor table (IDT) | Use an event number, called a vector, to look up a code selector, entry address and stack choice. |

Follow `install_exceptions` into `load_descriptors` in [entry.S](../entry.S).
The assembly loads the new tables. The unusual `lretq` consumes an address
and a code selector the routine just pushed. Execution continues at
`.Lreload` under the new code segment.

Now follow vector 2, a non-maskable interrupt (NMI). Its IDT entry selects
IST slot 3. The CPU switches to that stack before entering `fault_entry`.
The handler aligns the stack and calls `stop`. The
[guest test](../../tools/check_guest.py) injects this event after normal
commands and waits for the diagnostic and reset.

## Why stop the disk before changing mappings?

A disk controller can move data directly into RAM. CPU page permissions
alone cannot stop that. Even after firmware exits, NVMe may still have
its old work queues. [q35.c](../q35.c) finds the controller through PCI
configuration ports, reads its register address and asks it to disable
itself. It checks the result and clears permission to initiate bus transfers.

The [DMAR walk](dma.md#which-unit-checks-this-requester) matches the
boot requester to a remapping unit. The HAL validates its register page
and derives the fault and invalidation offsets from the unit itself.

Before switching page tables, the HAL [tests device memory permissions](dma.md)
with three NVMe admin commands. Follow the same page from a permitted
write to a denied retry, then see why the controller stops a second time.

The [measured register values](../../boot/docs/first-boot.md) come
from this particular emulated device. The monitor retains those values so
`STATUS` can report them after the controller's registers disappear from
the CPU's address space. The native guest leaves the disk offline.

## How a page becomes inaccessible

A virtual address names a byte from the CPU's point of view. A physical
address identifies the destination in RAM or a device. A page table relates
the two and sets permissions. Here we keep the numbers equal wherever we
allow access. This is an **identity mapping**.

In [`map`](../protection.c), follow the example address `0x12F02A`.
At shifts 39, 30 and 21 the three table indices are zero. At shift 12,
the final index is `0x12F`. The bottom twelve bits select byte `0x02A`
within the page. If an entry is absent the CPU faults instead of accessing
the byte. This is how the unused page below each stack acts as a guard.

The four groups of instructions in `protect_image` enable execute-disable
permissions, enforce write protection in kernel mode, discard global
translations and install the new root in register CR3. The next instruction,
current stack, tables and fault handlers must all remain reachable.
`make test` reads CR3 and walks these tables independently from the host.

## What go leaves running

At the [armed developer prompt](../../monitor/docs/operator.md#give-up-the-machine),
`go` accepts one hexadecimal address inside the physical scratch page.
The monitor discards a parked process without resuming it. The HAL checks
the entry against the actual array, independently of any earlier placement.

1. [Quiesce the console](../serial.c). Keep IF clear, verify the active
   routes, mask every external and local input and cancel the timer. Disable UART
   interrupts, clear queued receive bytes and wait for the transmitter to
   empty. COM1 remains at 115200 8N1 with FIFOs enabled. Direct NMI and processor
   exceptions can still take the emergency path.
2. [Retire devices](../q35.c). Between driver calls no device may own the
   bus. Check all functions on the pinned board, verify the NVMe binding,
   disable the controller, clear its queue addresses and repeat the
   [VT-d revocation and drain](../vtd.c). Translation stays on with an
   empty root. Remove the temporary MMIO mappings. A failed check takes
   [STOP](../serial.c), which attempts a diagnostic and resets Q35.
3. [Seal scratch](../protection.c). The single CPU uses the kernel CR3
   with no global or tagged translations. Only the identity mapping names
   this page. The process window is disconnected. Clear write permission
   while NX is still set and reload CR3 to flush old writable translations.
   Then clear NX and reload again. The page is supervisor RX. Other data
   stays NX. The jump stub, descriptor tables and guarded stacks remain
   mapped throughout.
4. [Jump](../handoff.S). The CPU remains in x86-64 long mode at CPL 0
   with paging, WP and NX enabled, IF and DF clear. RSP points just past
   the 16 KiB bootstrap stack, ready for a downward push. The jump creates
   no return address. There is no register argument contract, service
   interface or guarantee of recovery once the operator takes control.

The [build check](../../tools/build.py) includes the entire path from
`enter` and separately reports `raw_handoff` with its return-address
slot. It accepts only the exact four-instruction stub. The stack bound
ends at the jump, as specified in [C6](https://github.com/Mega-DOS/MD-Design/blob/main/docs/specs/06-base-languages.md#c6--recursion-and-assembly).

## Which video pages are safe?

The firmware record claims that a display starts at a physical address.
Before allowing writes, [`display_bar`](../q35.c) checks the QEMU standard
VGA function found by the PCI scan. It disables bus mastering, then temporarily
turns off the device's response to memory addresses. That lets the HAL
measure the first base address register (BAR0) without moving a live
window over another device.

Write all ones, read back the address bits, then restore and verify the
old base before turning memory decoding back on. The pinned 16 MiB
window returns `0xFF000000` after dropping the four attribute bits.
The 24 low zero bits mean 2²⁴ bytes per aligned window. The guest never
needs the adapter to initiate transfers. It verifies the restored command
with bus mastering off. The BAR must fit between the 2 GiB end of the user
window and the Q35 chipset reservation. This excludes low RAM and its legacy hole, VT-d,
both APICs and flash. We also exclude the active ECAM, all four NVMe pages,
the adapter's own register page and the chipset's AHCI BAR. An enabled
VGA option ROM is unsupported.

[`video_span`](../video.c) requires the firmware base to match that
window and accepts direct RGB or BGR pixels. A row can have padding.
With a width of 14 and stride of 16, three visible rows need
`(2 × 16 + 14) × 4 = 184` bytes. The validator subtracts the final row
and divides the remaining space by the stride before multiplying.
Even very large input values cannot wrap a large request into a small one.

On our 1280 × 800 guest the last pixel ends at byte 4,096,000.
[`protect_image`](../protection.c) maps 1,000 writable, supervisor-only,
non-executable 4 KiB pages at `0x80000000`. UTM's 800 × 600 mode needs
1,920,000 bytes starting at `0xC0000000`. Rounding up covers 469 pages.
No other part of either BAR is mapped. Video memory lies outside the
128 MiB RAM ledger. The extra page tables live inside the guest image.
With the [buffer pool](../../monitor/docs/README.md#follow-a-named-buffer),
the two display boots used eleven and nine tables respectively.
The serial boot used eight. The image
reserves eighteen slots. A different load address can make this image
cross two 2 MiB boundaries, requiring three leaf tables for the image alone.

An absent or unsuitable mode leaves the surface empty. The same monitor
then operates over COM1 alone. To follow a pixel store, continue to the
[bitmap renderer](../../display/docs/README.md).

## Which port can arm the monitor?

Only COM1 can accept serial commands on this board. A floating bus
at loader entry triggers the [firmware display stop](../../boot/docs/README.md#when-the-serial-console-is-missing).
After exit the [emergency path](../serial.c) probes the designated 16550A on
eight byte ports starting at `3F8`. This lets a failed CPU check or
a broken ACPI directory report a reason. No input handler is armed.

Normal operation requires the Q35 host bridge and ICH9 LPC bridge.
The [firmware checks](../q35/resources.c) accept one revision 3 FADT
and, if supplied, a legacy 16550 SPCR, revisions 1–3. Both OVMF pairs
omit the SPCR. In that case the board supplies the port, 1.8432 MHz
clock, IRQ4 and byte spacing. A description of another UART, duplicate
table or independent debug port stops startup. If an SPCR also names
a global interrupt, the MADT must agree before any route is enabled.

The [UART probe](../q35/uart_io.h) rejects a floating bus, checks the
scratch register with two patterns, reads back the divisor and checks
FIFO support. Dividing the input clock by 16 with divisor 1 gives
115200 baud. It selects eight data bits, no parity and one stop bit,
then discards firmware input. A fresh check after ACPI validation
establishes the same port for reading, sending, BREAK, recovery and GO.

Only the FADT's 8042 flag allows probing the keyboard at byte ports
`60` and `64`. Even then a screen, a route and a bounded command
exchange must all succeed. With no FADT the monitor stays on serial
input and uses the emergency reset mechanism.

Both tested FADTs request a byte write of `0F` to I/O port `CF9`
for reset. This Q35 port also accepts `06`, the board's fallback before
validation or when firmware supplies no reset register. An unsupported
advertised reset is a startup error. A conflicting host or LPC bridge ID
removes even the fallback and the CPU halts. If the transmitter sticks, the HAL
requests reset directly. If that returns it halts with interrupts masked.

## Where the interrupt routes came from

An ISA interrupt number, an I/O APIC pin and a CPU vector answer
different questions. Which device needs service? Which wire carries the
signal? Which handler should run?

Both tested OVMF configurations supply a 120-byte [MADT](../GLOSSARY.md).
The I/O APIC starts at global system interrupt zero. The timer on ISA
line 0 goes to pin 2. Lines 5, 9, 10 and 11 request active-high,
level-triggered delivery. The table leaves COM1 on line 4 and the
keyboard on line 1, with the ISA defaults of active-high, edge-triggered
delivery. It routes the nonmaskable interrupt to local input 1.

The [decoder](../q35/madt.c) accepts revision 3, one enabled processor,
one I/O controller, PC/AT PICs and one local NMI. It applies a local
address override and converts each global interrupt to a pin by
subtracting the controller's first interrupt. Conflicts and unknown
records stop startup. A missing optional keyboard leaves its pin masked.

The [board](../q35/apic.c) checks the CPU ID and enabled xAPIC base,
the two register pages and the live controller IDs, versions and pin
count. It requires the integrated six-entry local controller and a
version 0x20 I/O APIC. Both pages must fit between 2 GiB and the MSI
window, clear of chipset registers and other decoders. Only the local
APIC may occupy the first MSI page. It masks both legacy PICs and all inherited
routes, clears the old countdown, then installs the selected NMI input
and console routes. A level-triggered input stays masked from the
interrupt acknowledgement until polling has drained both devices.
GO refuses to proceed with a pending or in-service vector. The [timer](../q35/timer.c) checks the divide-by-16
setting and 250,000 initial count on each arm and zero on cancellation.

At the monitor prompt, QEMU's `info pic` shows the destination, vector,
polarity, trigger and mask on each pin. `info lapic` reports the local
timer, interrupt inputs and pending vectors. In a serial-only boot look
for vector 68 on the COM1 route. With a working local keyboard and
display, look for vector 65 on the keyboard route as well. The kernel
uses vector 80 for preemption. Its countdown limits one turn on the
tested machine. It provides no elapsed-time guarantee.

## How a byte wakes the CPU

COM1 is the first serial port. Its UART chip sends and receives bytes.
[serial.c](../serial.c) can poll the chip by reading a status register,
but constantly polling an idle keyboard would keep the CPU busy.

1. When there is no input, `console_read` enables ordinary interrupts and
   halts. The exact instruction pair matters. See the comment beside `sti`.
2. The UART signals interrupt line 4. The I/O Advanced Programmable Interrupt
   Controller (APIC) routes the signal to the CPU's local APIC, which
   delivers vector `0x44`.
   The vector number and the physical line number serve different purposes.
3. The CPU saves its return state. [`irq_entry`](../entry.S) saves the
   registers a C call could overwrite and calls `console_interrupt`.
4. The handler saves line errors, acknowledges the interrupt and returns.
   `iretq` restores the CPU's interrupted state. The waiting code now checks
   status again and reads the data byte.

Why save line errors? Reading status can clear the BREAK indication. Even
a check for transmitter space can consume it. The HAL preserves the flag
so a [BREAK](../GLOSSARY.md) still differs from receiving a zero byte.

## Why a FIFO flush isn't enough

A UART FIFO is a small queue on the device. COM1 also has queues in
QEMU and on the host. Suppose a transfer fails with `POKE` still waiting
in a host pipe. Emptying the UART alone gives those bytes room to arrive.

[`uart_condition`](../uart.h) decodes the Line Status Register. Bit 3
means a bad stop bit, a framing error. Bit 4 means BREAK. Both can end
a transfer. [`console_read`](../serial.c) handles a saved condition before
reading the data register. It clears the receive FIFO so the zero byte
that can accompany BREAK cannot escape into the editor.

The [trusted Q35 adapter](../../tools/docs/README.md#how-to-replace-a-broken-connection)
and [`serial_after_reset`](../serial.c) share one byte outside the serial
stream. The 16550 scratch register at COM1 base `3F8` plus 7 is I/O port
`3FF` in hex. It is separate from the monitor's 4 KiB scratch RAM.

| Scratch byte | Writer | Meaning |
| --- | --- | --- |
| `Q` | Guest | Discard input. Even a repeated BREAK on this connection leaves the editor closed. |
| `C` | Host via QMP | Both directions have been replaced. Send a wake-up BREAK. |
| `E` | Guest | Both FIFOs and saved errors are clear. Send ENQ now. |
| `00` hex | Guest | The first event arrived. Anything except ENQ starts recovery again. |

A scratch write alone generates no interrupt. The second BREAK wakes
the halted CPU so it can check for `C`. An incoming data byte with
value `43` hex (ASCII C) reaches a different port and cannot set this flag.
This convention depends on the private emulator control channel.
A physical board would need its own way to confirm the link reset.

## What if BREAK arrives while sending?

An export can keep the CPU busy polling for transmitter space.
[`serial_write_data`](../serial.c) checks the saved line condition after
every write. A BREAK or UART error stops transmission and leads back to
the same reset sequence. There may still be bytes in flight, so the host
also discards the old receive queue. See [the two checksum loops](../../monitor/docs/README.md#follow-a-file-through-com1).

## How the keyboard wakes the CPU

At the native prompt, press **H** in the [guest window](../../tools/docs/README.md#how-to-try-the-keyboard).
COM1 receives nothing from this key. The Q35 keyboard controller raises
interrupt line 1. Follow [`route`](../serial.c). The redirection pair
for line 1 starts at register `0x10 + 2 × 1 = 0x12`. The HAL writes
the CPU destination first, then selects vector `0x41` and unmasks it.
Line 4 still uses vector `0x44` for COM1.

Both vectors enter the same [assembly stub](../entry.S). A wakeup tells
us to check the devices. It does not tell us which data is still pending.
The CPU saves its return state. The stub saves seven registers, reserves
the 32 bytes expected by a C call and calls `console_interrupt`.
That routine preserves any serial error, acknowledges the local APIC
and leaves the actual bytes for `console_read`.

### What comes out of the keyboard port?

A **scan code** identifies a key position. When authorized, [keyboard.c](../keyboard.c)
disables both i8042 ports and discards queued bytes. It keeps the mouse
disabled, selects keyboard scan set 2 and asks the controller to translate
to [set 1](https://wiki.osdev.org/PS/2_Keyboard#Scan_Code_Set_1).
It checks for the keyboard's `FA` acknowledgement after every command and
argument. A missing controller or failed exchange leaves IRQ1 unused.
The monitor still accepts COM1.

The two port numbers each have a read and a write meaning.

| Port | Read | Write |
| --- | --- | --- |
| `0x64` | Status, including whether a byte is ready | Controller command |
| `0x60` | Next byte | Keyboard command or data for a pending controller command |

Look at [`decode_key`](../keys.c). The press of **H** gives `0x23`.
The entry at that index holds lowercase `h`. Releasing the key gives
`0xA3`, the same number with bit 7 set. Ignoring the release keeps a
single tap from printing twice. Shift releases matter because they change
how the next press is interpreted. Delete starts with an extra `0xE0`.
The decoder remembers that prefix even when the CPU sleeps between bytes.

The [QEMU controller](https://github.com/qemu/qemu/blob/v10.0.0/hw/input/pckbd.c)
and [keyboard model](https://github.com/qemu/qemu/blob/v10.0.0/hw/input/ps2.c)
are the target of this Stage 0 path. It serves the armed developer monitor.
A general console driver for ordinary applications remains separate.

For instruction details see the [Intel manuals](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html),
volumes 2 and 3. The [serial experiment](https://github.com/Mega-DOS/MD-Design/blob/main/research/serial-break.md)
explains the Q35 observations behind this code.

Next, [follow that byte into a command](../../monitor/docs/README.md).
