// hal/q35/apic.h  |  Match Q35 interrupt controllers to the running CPU.
//
// One bootstrap CPU in memory-mapped xAPIC mode. See ../docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "madt.h"
#include "resources.h"
#include "board.h"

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

enum console_input { UART_INPUT, KEY_INPUT, INPUT_COUNT };
enum { MASKED = 1 << 16, LEVEL = 1 << 15 };
struct binding { unsigned index; uint32_t entry, destination; };

static inline bool input_binding(const struct madt *m, unsigned pins, enum console_input input,
                                 const struct console_resources *console, struct binding *route) {
    unsigned pin, source = input == UART_INPUT ? console->irq : 1;
    unsigned vector = input == UART_INPUT ? SERIAL_VECTOR : KEYBOARD_VECTOR;
    if (!q35_pin(m, pins, source, &pin)) return false;
    if (input == UART_INPUT && console->check_gsi && m->isa[source].gsi != COM1_IRQ)
        return false;
    // Each pin uses two 32-bit registers from selector 0x10 onwards.
    route->index = 0x10 + 2 * pin;
    route->destination = (uint32_t)m->cpu_id << 24;
    route->entry = vector | m->isa[source].flags;
    return true;
}

static inline uint32_t wake_entry(uint32_t entry, bool waiting) {
    return !waiting && (entry & LEVEL) ? entry | MASKED : entry;
}

static inline bool apic_idle(volatile const uint32_t *bank) {
    // Each 32-vector group has an in-service and a pending bitmap.
    for (unsigned offset = 0; offset < 0x80; offset += 16)
        if (bank[(0x100 + offset) / 4] || bank[(0x200 + offset) / 4]) return false;
    return true;
}

void start_interrupts(const struct madt *m, const struct console_resources *console);
bool keyboard_routable(void);
void enable_input(enum console_input input);
void console_wake(bool waiting);
void stop_interrupts(void);
