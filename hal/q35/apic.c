// hal/q35/apic.c  |  Bind one Q35 local APIC and its I/O controller.
//
// Only the bootstrap CPU runs. Keep IF clear during all selector/window
// operations. See ../docs/README.md#where-the-interrupt-routes-came-from.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "apic.h"
#include "board.h"
#include "../hal.h"
#include "cpu.h"

// These identity addresses stay mapped across user entry. switch.S can
// acknowledge a stale tick without borrowing another kernel register.
volatile uint32_t *lapic, *apic_eoi;
static volatile uint32_t *io;
static const struct madt *wiring;
static unsigned pins;
enum { MASKED = 1 << 16, NMI = 4 << 8, REDIRECT = 0x10 };

static uint32_t read_io(unsigned index) {
    io[0] = index;
    return io[4];
}

static void write_io(unsigned index, uint32_t value) {
    io[0] = index;
    io[4] = value;
}

static void mask_inputs(void) {
    for (unsigned pin = 0; pin < pins; ++pin) {
        unsigned low = REDIRECT + 2 * pin;
        write_io(low, MASKED);
        if (!(read_io(low) & MASKED)) stop("I/O APIC mask");
    }
    // Integrated xAPIC with six local vector table entries. Mask both
    // external inputs, performance, thermal and error events.
    disarm_slice_timer();
    for (unsigned reg = 0x330; reg <= 0x370; reg += 16) {
        lapic[reg / 4] = MASKED;
        if (!(lapic[reg / 4] & MASKED)) stop("local APIC mask");
    }
}

void start_interrupts(const struct madt *m) {
    wiring = m;
    lapic = (volatile uint32_t *)m->local;
    apic_eoi = lapic + 0xb0 / 4;
    io = (volatile uint32_t *)m->io;
    uint32_t id = read_io(0), version = read_io(1);
    pins = apic_pins(m, lapic[0x20/4], lapic[0x30/4], id, version);
    unsigned pin;
    if (!pins || !q35_pin(m, pins, 4, &pin)) stop("APIC topology");
    // Firmware confirmed the PC/AT pair. Keep both legacy PICs masked.
    out8(0x21, 0xff);
    out8(0xa1, 0xff);
    if (in8(0x21) != 0xff || in8(0xa1) != 0xff) stop("legacy PIC mask");
    mask_inputs();
    unsigned lint = (0x350 + 16 * m->lint) / 4;
    lapic[lint] = NMI | m->nmi_flags;
    lapic[0xf0/4] = (1 << 8) | SPURIOUS_VECTOR;
    lapic[0x80/4] = 0;
    if (lapic[lint] != (NMI | m->nmi_flags) || lapic[0xf0/4] != (0x100 | SPURIOUS_VECTOR)
        || lapic[0x80/4]) stop("local APIC setup");
}

struct binding { unsigned low; uint32_t vector, destination; };
static struct binding routes[2];

bool can_route(unsigned source) {
    unsigned pin;
    return q35_pin(wiring, pins, source, &pin);
}

static void verify(const struct binding *r) {
    // Delivery status and remote IRR belong to the controller.
    uint32_t low = read_io(r->low) & ~((1u << 12) | (1u << 14));
    if (low != r->vector || read_io(r->low + 1) != r->destination)
        stop("console IRQ binding");
}

void enable_input(unsigned source, unsigned vector) {
    unsigned pin;
    if (!q35_pin(wiring, pins, source, &pin)) stop("console IRQ");
    struct binding *r = &routes[vector == KEYBOARD_VECTOR];
    r->low = REDIRECT + 2 * pin;
    r->destination = (uint32_t)wiring->cpu_id << 24;
    r->vector = vector | wiring->isa[source].flags;
    // Write the destination while masked. The low word unmasks last.
    write_io(r->low + 1, r->destination);
    write_io(r->low, r->vector);
    verify(r);
}

void stop_interrupts(void) {
    // Verify what we actually enabled before masking the entire unit.
    for (unsigned i = 0; i < 2; ++i)
        if (routes[i].low) verify(&routes[i]);
    mask_inputs();
    if (in8(0x21) != 0xff || in8(0xa1) != 0xff) stop("GO legacy PIC");
}
