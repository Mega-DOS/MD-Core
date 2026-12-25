// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
#include "hal.h"
#include "x86.h"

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

void serial_init(void) {
    out8(LCR, 3);
    out8(IER, 0);
    out8(LCR, 0x83);
    out8(DATA, 1);
    out8(IER, 0);
    out8(LCR, 3);
    out8(IIR, 7);
    out8(MCR, 0x0b);
    status();
}

void serial_write(uint8_t byte) {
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
            int event = errors & 0x10 ? SERIAL_BREAK : SERIAL_ERROR;
            errors = 0;
            out8(IIR, 3); // discard uncertain receiver contents
            return event;
        }
        if (sample & 1) return in8(DATA);
        __asm__ volatile("sti; hlt; cli" ::: "memory");
    }
}

void route_serial(void) {
    out8(0x21, 0xff);
    out8(0xa1, 0xff);
    volatile uint32_t *local = (volatile uint32_t *)LOCAL_APIC;
    volatile uint32_t *io = (volatile uint32_t *)IO_APIC;
    local[0x320/4] = local[0x350/4] = 1 << 16;
    local[0x360/4] = 4 << 8; // LINT1 delivers NMI to its dedicated IST
    local[0xf0/4] = 0x1ff;
    local[0x80/4] = 0;
    *io = 0x19; // GSI 4, high then low
    io[4] = local[0x20/4];
    *io = 0x18;
    io[4] = SERIAL_VECTOR;
    out8(IER, 5);
}
