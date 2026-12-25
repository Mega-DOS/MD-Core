// hal/uart.h  |  Decode one 16550 Line Status Register sample.
//
// Both the interrupt handler and a transmitter poll can see the first
// indication of trouble. Keep the result until the receiver takes it.
// See docs/README.md for the bit layout and host injection tests.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "hal.h"

static inline int uart_condition(int pending, uint8_t status) {
    // Bit 4 is BREAK. It takes precedence even when the UART also reports
    // a framing error. Bits 1, 2 and 3 mean overrun, parity and framing.
    // Bit 0 means there is data, which can include a synthetic NUL on
    // BREAK. Only the receiver may decide whether to consume that byte.
    if (status & 0x10) return SERIAL_BREAK;
    if (!pending && (status & 0x0e)) return SERIAL_ERROR;
    return pending;
}
