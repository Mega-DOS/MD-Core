// hal/serial.c  |  Run COM1 and wake the monitor on either console input.
//
// One CPU polls the UART with ordinary interrupts masked. It opens a
// brief interrupt window to sleep for input. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "uart.h"
#include "x86.h"
#include "keyboard.h"

// COM1 uses consecutive I/O ports. Offset 2 reads Interrupt Identification
// (IIR) but writes FIFO Control. LSR is Line Status. Only status() reads it.
enum { DATA = 0x3f8, IER, IIR, LCR, MCR, LSR, MSR, SCR };
static volatile int condition;
static volatile uint64_t interrupts;

// Every LSR read can acknowledge BREAK, including transmitter polling.
// Only enable interrupts in the idle wait. No concurrent queue consumer.
static uint8_t status(void) {
    uint8_t sample = in8(LSR);
    condition = uart_condition(condition, sample);
    return sample;
}

// Select eight data bits, no parity and one stop bit. With the divisor
// latch clear, offset 1 is the interrupt enable register. Setting bit 7 of
// LCR temporarily makes offsets 0 and 1 the two halves of a baud divisor.
void serial_init(void) {
    out8(LCR, 3);
    out8(IER, 0);
    out8(LCR, 0x83);
    // Divisor 1 selects 115200 baud on this UART. Clear the latch again
    // before enabling the queues and the OUT2 interrupt gate.
    out8(DATA, 1);
    out8(IER, 0);
    out8(LCR, 3);
    out8(IIR, 7);
    out8(MCR, 0x0b);
    out8(SCR, 0);
    status();
}

void serial_write(uint8_t byte) {
    // Bit 5 means the transmitter can accept a byte. STOP itself uses this
    // path, so reset directly on timeout. Calling STOP here would recurse.
    for (unsigned i = 0; i < 1000000; ++i) {
        if (status() & 0x20) {
            out8(DATA, byte);
            return;
        }
    }
    out8(0xcf9, 6);
    for (;;) __asm__ volatile("cli; hlt");
}

bool serial_write_data(uint8_t byte) {
    // A large export could take seconds. serial_write polls the line
    // status on every byte, so stop at the first observed BREAK or error
    // instead of waiting for the receiver's ACK at the end of the frame.
    serial_write(byte);
    return !condition;
}

[[noreturn]] void stop(const char *reason) {
    const char *prefix = "\r\nSTOP  ";
    while (*prefix) serial_write(*prefix++);
    while (*reason) serial_write(*reason++);
    serial_write('\r');
    serial_write('\n');
    // Q35 full system reset, -no-reboot in the test harness.
    out8(0xcf9, 6);
    for (;;) __asm__ volatile("cli; hlt");
}

void console_interrupt(void) {
    // A pending CPU vector can outlive the UART event. Bit 0 set means
    // nothing is pending. Either way, signal End Of Interrupt to the local
    // APIC at offset B0. A keyboard IRQ uses the same entry and wakes the
    // same loop. Leave both devices' data bytes for console_read.
    if (!(in8(IIR) & 1)) {
        status();
        ++interrupts;
    }
    *(volatile uint32_t *)(LOCAL_APIC + 0xb0) = 0;
}

uint64_t serial_interrupts(void) {
    return interrupts;
}

struct input console_read(void) {
    for (;;) {
        uint8_t sample = status();
        if (condition) {
            // A real BREAK can leave a synthetic zero in the receive FIFO.
            // Test the saved line condition before fetching a data byte.
            int event = condition;
            condition = 0;
            out8(IIR, 3); // discard uncertain receiver contents
            return (struct input){COM1, event};
        }
        if (sample & 1) return (struct input){COM1, in8(DATA)};
        int key = keyboard_poll();
        if (key != NO_KEY) return (struct input){KEYBOARD, key};
        // Starting with interrupts masked, STI defers delivery until after
        // the next instruction. Keep HLT adjacent so a byte cannot wake us
        // just before we go to sleep. CLI restores exclusive polling on return.
        __asm__ volatile("sti; hlt; cli" ::: "memory");
    }
}

bool process_break(void) {
    // During RUN, drain the UART on each timer tick so ordinary bytes
    // cannot hide a later BREAK or become a command at the next prompt.
    // status() saves the first line condition even on an IRQ path.
    for (unsigned i = 0; i < 16; ++i) {
        uint8_t sample = status();
        if (condition == SERIAL_BREAK) {
            condition = 0;
            out8(IIR, 3);
            return true;
        }
        condition = 0;
        if (!(sample & 1)) break;
        in8(DATA);
    }
    return false;
}

int serial_read(void) {
    // Drain key events too. A local Return must never end a frame or
    // submit a half-typed command when the prompt comes back.
    for (;;) {
        struct input event = console_read();
        if (event.source == COM1) return event.byte;
    }
}

int serial_after_reset(void) {
    // Q35 fixture only. Offset 7 is the UART's scratch register. Neither
    // incoming bytes nor BREAK can change it. The trusted QMP adapter
    // observes Q (quarantined), replaces both ends of the COM1 stream,
    // writes C (changed), then sends BREAK to wake the sleeping CPU.
    // The old connection can still deliver an entire, plausible dialogue
    // while we wait. Discard everything, even ENQ or another BREAK.
    out8(SCR, 'Q');
    while (serial_read() != SERIAL_BREAK || in8(SCR) != 'C') {}

    // Only now can we discard the last on-device bytes without more old
    // traffic arriving. FIFO control bits 0, 1 and 2 enable the queues
    // and clear receive and transmit respectively. Clear saved errors
    // before inviting the host to send its first new byte.
    out8(IIR, 7);
    status();
    condition = 0;
    out8(SCR, 'E');
    int first = serial_read();
    out8(SCR, 0);
    return first;
}

static void route(unsigned line, unsigned vector) {
    volatile uint32_t *local = (volatile uint32_t *)LOCAL_APIC;
    volatile uint32_t *io = (volatile uint32_t *)IO_APIC;
    // Each input has two 32-bit redirection registers starting at 0x10.
    // Select the high half and write our CPU ID through the window at
    // byte 16. Only then does writing the low half unmask this vector.
    *io = 0x11 + 2 * line;
    io[4] = local[0x20/4];
    *io = 0x10 + 2 * line;
    io[4] = vector;
}

void route_console(bool have_screen) {
    // Mask both legacy interrupt controllers. Route the board's line
    // through the I/O APIC to the local APIC instead. Divide byte offsets
    // by four here because each array element is a 32-bit register.
    out8(0x21, 0xff);
    out8(0xa1, 0xff);
    volatile uint32_t *local = (volatile uint32_t *)LOCAL_APIC;
    local[0x320/4] = local[0x350/4] = 1 << 16;
    local[0x360/4] = 4 << 8; // LINT1 delivers NMI to its dedicated IST
    local[0xf0/4] = 0x1ff;
    local[0x80/4] = 0;
    if (have_screen && keyboard_init()) route(1, KEYBOARD_VECTOR);
    route(4, SERIAL_VECTOR);
    // Enable received data (bit 0) and line status (bit 2, including BREAK).
    out8(IER, 5);
}

void quiesce_console(void) {
    // No more interrupt windows. Mask the two monitor routes, cancel
    // any slice timer and leave the legacy PICs masked as at startup.
    __asm__ volatile("cli" ::: "memory");
    volatile uint32_t *local = (volatile uint32_t *)LOCAL_APIC;
    volatile uint32_t *io = (volatile uint32_t *)IO_APIC;
    const unsigned masked = 1 << 16;
    local[0x320/4] = masked;
    local[0x380/4] = 0;
    if (!(local[0x320/4] & masked) || local[0x380/4]) stop("GO timer");
    for (unsigned line = 1; line <= 4; line += 3) {
        *io = 0x10 + 2 * line;
        io[4] = masked;
        if (!(io[4] & masked)) stop("GO IRQ");
    }

    // LCR still selects the data registers. Disable UART interrupts,
    // discard queued input and wait for both FIFO and shift register
    // empty (TEMT, bit 6). Leave the port ready for polled output.
    out8(IER, 0);
    if (in8(IER) || in8(LCR) != 3) stop("GO UART");
    out8(IIR, 3);
    for (unsigned i = 0; i < 1000000; ++i)
        if (status() & 0x40) return;
    stop("GO transmitter");
}
