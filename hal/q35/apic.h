// hal/q35/apic.h  |  Match Q35 interrupt controllers to the running CPU.
//
// One bootstrap CPU in memory-mapped xAPIC mode. See ../docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "madt.h"

static inline bool xapic_mode(const struct madt *m, uint8_t initial_id, uint64_t base_msr) {
    // IA32_APIC_BASE must name the same page, with just BSP and enable
    // set. Bit 10 would switch even the EOI register to the x2APIC ABI.
    return initial_id == m->cpu_id && base_msr == (m->local | 0x900);
}

static inline unsigned apic_pins(const struct madt *m, uint32_t cpu_id, uint32_t version,
                                 uint32_t io_id, uint32_t io_version) {
    // The integrated local APIC must expose all six LVT entries, including
    // its countdown timer. IOAPICVER encodes the last supported pin.
    if (cpu_id != (uint32_t)m->cpu_id << 24 || (version & 0xf0) != 0x10
        || ((version >> 16) & 255) != 5 || io_id != (uint32_t)m->io_id << 24
        || (io_version & 255) != 0x20) return 0;
    unsigned pins = ((io_version >> 16) & 255) + 1;
    return pins <= Q35_IO_PINS_MAX ? pins : 0;
}

void start_interrupts(const struct madt *m);
bool can_route(unsigned source);
void enable_input(unsigned source, unsigned vector);
void stop_interrupts(void);
