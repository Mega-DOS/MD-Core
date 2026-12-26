// hal/q35/uart_io.h  |  Control the Q35 designated UART at the I/O boundary.
//
// Include after in8, out8 and cpu_halt. Q35 exposes consecutive I/O
// ports for its 16550A-compatible UART. See ../docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "../uart.h"
#include "resources.h"

// Offset 2 reads interrupt identification but writes FIFO control.
enum { DATA = 0, IER, IIR, LCR, MCR, LSR, MSR, SCR };

static inline bool uart_absent(uint16_t port) {
    return in8(port + LSR) == UINT8_MAX;
}

static inline bool uart_fifo_works(uint16_t port) {
    // Both high IIR bits indicate working FIFOs on the 16550A. A
    // firmware-enabled FIFO already reports its capability.
    uint8_t fifo = in8(port + IIR) & 0xc0;
    if (fifo) return fifo == 0xc0;
    out8(port + IIR, 1);
    if ((in8(port + IIR) & 0xc0) == 0xc0) return true;
    out8(port + IIR, 0);
    return false;
}

static inline bool uart_prepare(uint16_t port, uint32_t clock) {
    // The board has already reserved this single consecutive I/O range.
    // A floating bus returns all ones. Stop before writing any register.
    if (port != COM1_PORT || clock != COM1_CLOCK || uart_absent(port))
        return false;

    uint8_t scratch = in8(port + SCR);
    out8(port + SCR, 0xa5);
    bool scratch_works = in8(port + SCR) == 0xa5;
    out8(port + SCR, 0x5a);
    scratch_works &= in8(port + SCR) == 0x5a;
    out8(port + SCR, scratch);
    if (!scratch_works) return false;

    // Bit 7 selects the divisor latches in place of DATA and IER.
    // Verify that switch before accessing either overlapping port.
    uint8_t line = in8(port + LCR);
    out8(port + LCR, line | 0x80);
    if (in8(port + LCR) != (line | 0x80)) {
        out8(port + LCR, line);
        return false;
    }
    uint8_t low = in8(port + DATA), high = in8(port + IER);
    // A 1.8432 MHz clock divided by 16 and a divisor of 1 is 115200 baud.
    out8(port + DATA, 1);
    out8(port + IER, 0);
    if (in8(port + DATA) != 1 || in8(port + IER) != 0 || !uart_fifo_works(port)) {
        out8(port + DATA, low);
        out8(port + IER, high);
        out8(port + LCR, line);
        return false;
    }

    // Select 8N1 with DATA and IER active. Keep interrupts disabled;
    // OUT2 gates the UART's interrupt onto the board once IER is enabled.
    out8(port + LCR, 3);
    if (in8(port + LCR) != 3) return false;
    out8(port + IER, 0);
    if (in8(port + IER) != 0) return false;
    out8(port + MCR, 0x0b);
    if (in8(port + MCR) != 0x0b) return false;
    // Drop firmware bytes and acknowledge any stale line conditions
    // before the caller starts handling input.
    out8(port + IIR, 7);
    out8(port + SCR, 0);
    return in8(port + LSR) != UINT8_MAX;
}

static inline bool uart_disable(uint16_t port) {
    // Test LCR first. With DLAB set, writing offset 1 would change the
    // divisor rather than disable interrupts.
    if (in8(port + LCR) != 3) return false;
    out8(port + IER, 0);
    return in8(port + IER) == 0;
}

// Reading LSR can acknowledge BREAK even when checking the transmitter.
// A floating bus must never synthesize either input or a ready status.
static inline uint8_t uart_sample(uint16_t port, volatile int *pending) {
    uint8_t sample = in8(port + LSR);
    if (sample == UINT8_MAX || ((sample & 1) && (in8(port + LCR) & 0x80))) return UINT8_MAX;
    *pending = uart_condition(*pending, sample);
    return sample;
}

static inline bool uart_wait(uint16_t port, uint8_t mask, volatile int *pending) {
    for (unsigned i = 0; i < 1000000; ++i) {
        uint8_t sample = uart_sample(port, pending);
        if (sample == UINT8_MAX) return false;
        if ((sample & mask) == mask) return !(in8(port + LCR) & 0x80);
    }
    return false;
}

[[noreturn]] static inline void reset_board(const struct console_resources *r) {
    // Only the approved byte goes to this fixed register. If reset
    // returns, halt without attempting any further serial diagnostics.
    if (r->reset) out8(RESET_PORT, r->reset);
    cpu_halt();
}

static inline void uart_send(const struct console_resources *r, uint8_t byte,
                             volatile int *pending) {
    // THRE (bit 5) tells us the UART can accept another byte.
    if (!uart_wait(r->port, 0x20, pending)) reset_board(r);
    out8(r->port + DATA, byte);
}
