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
static const struct console_resources *resources;
static unsigned pins;
enum { NMI = 4 << 8, REDIRECT = 0x10 };

static void check_pics(void) {
    if (in8(0x21) != 0xff || in8(0xa1) != 0xff) stop("legacy PIC mask");
}

// Byte 0 selects the register visible through the window at byte 16.
// No other instruction stream may change that selection mid-access.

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

void start_interrupts(const struct madt *m, const struct console_resources *console) {
    resources = console;
    wiring = m;
    lapic = (volatile uint32_t *)m->local;
    apic_eoi = lapic + 0xb0 / 4;
    io = (volatile uint32_t *)m->io;
    uint32_t id = read_io(0), version = read_io(1);
    pins = apic_pins(m, lapic[0x20/4], lapic[0x30/4], id, version);
    struct binding serial;
    if (!pins || !input_binding(m, pins, UART_INPUT, console, &serial)) stop("APIC topology");
    // Firmware confirmed the PC/AT pair. Keep both legacy PICs masked.
    out8(0x21, 0xff);
    out8(0xa1, 0xff);
    check_pics();
    mask_inputs();
    unsigned lint = (0x350 + 16 * m->lint) / 4;
    lapic[lint] = NMI | m->nmi_flags;
    // SPIV bit 8 enables delivery. Zero task priority admits every vector.
    lapic[0xf0/4] = (1 << 8) | SPURIOUS_VECTOR;
    lapic[0x80/4] = 0;
    if (lapic[lint] != (NMI | m->nmi_flags) || lapic[0xf0/4] != (0x100 | SPURIOUS_VECTOR)
        || lapic[0x80/4]) stop("local APIC setup");
}

static struct binding routes[INPUT_COUNT];
static bool polling;

bool keyboard_routable(void) {
    struct binding route;
    return input_binding(wiring, pins, KEY_INPUT, resources, &route);
}

static void verify(const struct binding *r) {
    // Delivery status and remote IRR belong to the controller.
    uint32_t low = read_io(r->index) & ~((1u << 12) | (1u << 14));
    if (low != wake_entry(r->entry, !polling) || read_io(r->index + 1) != r->destination)
        stop("console IRQ binding");
}

void enable_input(enum console_input input) {
    struct binding *r = &routes[input];
    if (!input_binding(wiring, pins, input, resources, r)) stop("console IRQ");
    // Write the destination while masked. The low word unmasks last.
    write_io(r->index + 1, r->destination);
    write_io(r->index, r->entry);
    verify(r);
}

void console_wake(bool waiting) {
    // Both devices share a handler. A level may remain asserted until
    // polling consumes a byte. Mask before EOI and rearm just before
    // sleeping. An edge must remain enabled throughout to avoid loss.
    if (polling == !waiting) return;
    polling = !waiting;
    for (unsigned i = 0; i < INPUT_COUNT; ++i) {
        const struct binding *r = &routes[i];
        if (r->entry & LEVEL) {
            write_io(r->index, wake_entry(r->entry, waiting));
            verify(r);
        }
    }
}

void stop_interrupts(void) {
    for (unsigned i = 0; i < INPUT_COUNT; ++i)
        if (routes[i].index) verify(&routes[i]);
    mask_inputs();
    check_pics();
    // Masking cannot recall a vector already accepted by the CPU.
    if (!apic_idle(lapic)) stop("GO pending interrupt");
}
