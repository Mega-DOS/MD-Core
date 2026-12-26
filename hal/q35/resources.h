// hal/q35/resources.h  |  Bind the designated Q35 console and reset control.
//
// The caller supplies retained ACPI tables. The board still has to confirm
// device presence before normal I/O. See ../docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    COM1_PORT = 0x3f8, COM1_CLOCK = 1843200, COM1_IRQ = 4,
    RESET_PORT = 0xcf9, EMERGENCY_RESET = 6,
};

struct console_resources {
    uint16_t port;
    uint32_t clock;
    uint8_t irq, reset;
    bool keyboard;
    // The advertised I/O APIC GSI must agree with the MADT route for irq.
    bool check_gsi;
};

// A missing table is NULL with zero length. A present table must describe
// the supported Q35 resources. Only success publishes a binding.
bool q35_resources(const uint8_t *fadt, size_t fadt_bytes,
                   const uint8_t *spcr, size_t spcr_bytes,
                   struct console_resources *out);
