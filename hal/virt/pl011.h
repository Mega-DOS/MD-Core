// hal/virt/pl011.h  |  Bounded output through the selected PL011.
//
// Use the board's proven register page and inherited UART setup after
// firmware exit. See ../../boot/docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stdbool.h>
#include <stdint.h>

static inline bool pl011_put(volatile uint32_t *uart, uint8_t byte) {
    // PL011 FR at byte 0x18. TXFF (bit 5) indicates a full transmit
    // FIFO. This poll count limits work, it does not measure time.
    for (unsigned i = 0; i < 100000; ++i) {
        if (!(uart[6] & (1u << 5))) {
            uart[0] = byte; // DR at offset zero takes one data byte.
            return true;
        }
    }
    return false;
}
