// hal/q35/madt.h  |  Describe the interrupt wiring Q35 firmware supplied.
//
// One xAPIC CPU, one I/O APIC and legacy PICs that must be masked.
// See ../docs/README.md#where-the-interrupt-routes-came-from.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The selector is eight bits. Two redirection registers per pin start at 0x10.
enum { Q35_ISA_IRQS = 16, Q35_IO_PINS_MAX = 120 };

struct irq_route { uint32_t gsi, flags; };

struct madt {
    uint64_t local, io;
    uint32_t first_gsi, nmi_flags;
    uint16_t overrides;
    uint8_t cpu_id, io_id, lint;
    // Flags are ready for the polarity and trigger bits of APIC entries.
    struct irq_route isa[Q35_ISA_IRQS];
};

// Decode the exact retained ACPI table extent. The caller must match these
// facts against live controllers and validate the MMIO pages before use.
bool q35_madt(const uint8_t *table, size_t bytes, struct madt *out);

// Check every explicit override against the live I/O APIC pin count,
// then resolve the requested ISA source. IRQ2 is reserved for the PIC cascade.
bool q35_pin(const struct madt *m, unsigned pins, unsigned source, unsigned *pin);
