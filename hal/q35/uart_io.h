// hal/q35/uart_io.h  |  Control the Q35 designated UART at the I/O boundary.
//
// Include after in8 and out8 are available. Q35 exposes consecutive I/O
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
    if (port != COM1_PORT || clock != COM1_CLOCK || in8(port + LSR) == UINT8_MAX)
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

static inline bool uart_wait(uint16_t port, uint8_t mask, volatile int *pending) {
    for (unsigned i = 0; i < 1000000; ++i) {
        uint8_t sample = in8(port + LSR);
        if (sample == UINT8_MAX) return false;
        // Reading LSR can acknowledge an error or BREAK. Save it even
        // when the caller only needs the state of the transmitter.
        *pending = uart_condition(*pending, sample);
        if ((sample & mask) == mask) return true;
    }
    return false;
}
