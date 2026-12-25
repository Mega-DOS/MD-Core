// hal/serial.c  |  Run the monitor's COM1 byte stream and interrupt route.
//
// One CPU polls the UART with ordinary interrupts masked. It opens a
// brief interrupt window to sleep for input. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "hal.h"
#include "x86.h"

// COM1 uses consecutive I/O ports. Offset 2 reads Interrupt Identification
// (IIR) but writes FIFO Control. LSR is Line Status. Only status() reads it.
enum { DATA = 0x3f8, IER, IIR, LCR, MCR, LSR };
static volatile uint8_t errors;
static volatile uint64_t interrupts;

// Every LSR read can acknowledge BREAK, including transmitter polling.
// Only enable interrupts in the idle wait. No concurrent queue consumer.
static uint8_t status(void) {
    uint8_t sample = in8(LSR);
    errors |= sample & 0x1e;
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

void serial_interrupt(void) {
    // A pending CPU vector can outlive the UART event. Bit 0 set means
    // nothing is pending. Either way, signal End Of Interrupt to the local
    // APIC at offset B0. Leave the data byte for serial_read.
    if (!(in8(IIR) & 1)) {
        status();
        ++interrupts;
    }
    *(volatile uint32_t *)(LOCAL_APIC + 0xb0) = 0;
}

uint64_t serial_interrupts(void) {
    return interrupts;
}

int serial_read(void) {
    for (;;) {
        uint8_t sample = status();
        if (errors) {
            // A real BREAK can leave a synthetic zero in the receive FIFO.
            // Test the saved line condition before fetching a data byte.
            int event = errors & 0x10 ? SERIAL_BREAK : SERIAL_ERROR;
            errors = 0;
            out8(IIR, 3); // discard uncertain receiver contents
            return event;
        }
        if (sample & 1) return in8(DATA);
        // Starting with interrupts masked, STI defers delivery until after
        // the next instruction. Keep HLT adjacent so a byte cannot wake us
        // just before we go to sleep. CLI restores exclusive polling on return.
        __asm__ volatile("sti; hlt; cli" ::: "memory");
    }
}

void route_serial(void) {
    // Mask both legacy interrupt controllers. Route the board's line
    // through the I/O APIC to the local APIC instead. Divide byte offsets
    // by four here because each array element is a 32-bit register.
    out8(0x21, 0xff);
    out8(0xa1, 0xff);
    volatile uint32_t *local = (volatile uint32_t *)LOCAL_APIC;
    volatile uint32_t *io = (volatile uint32_t *)IO_APIC;
    local[0x320/4] = local[0x350/4] = 1 << 16;
    local[0x360/4] = 4 << 8; // LINT1 delivers NMI to its dedicated IST
    local[0xf0/4] = 0x1ff;
    local[0x80/4] = 0;
    // The I/O APIC has a selector at offset 0 and a window at offset 16.
    // Write the high half of line 4's entry first to select the CPU.
    // The low half unmasks the route to IDT vector 0x44.
    *io = 0x19; // GSI 4, high then low
    io[4] = local[0x20/4];
    *io = 0x18;
    io[4] = SERIAL_VECTOR;
    // Enable received data (bit 0) and line status (bit 2, including BREAK).
    out8(IER, 5);
}
