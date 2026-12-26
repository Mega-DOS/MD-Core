// hal/tests/test_madt.c  |  Check Q35 interrupt routing from retained ACPI bytes.
//
// Fixtures supply MADT bytes and the measured I/O APIC pin count.
// See ../docs/README.md#where-the-interrupt-routes-came-from.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include <assert.h>
#include <string.h>
#include "../q35/apic.h"
#include "../q35/bar.h"

// Captured from the pinned Q35 guest running under UTM.
static const uint8_t qemu_madt[] = {
    0x41, 0x50, 0x49, 0x43, 0x78, 0x00, 0x00, 0x00,
    0x03, 0x88, 0x42, 0x4f, 0x43, 0x48, 0x53, 0x20,
    0x42, 0x58, 0x50, 0x43, 0x20, 0x20, 0x20, 0x20,
    0x01, 0x00, 0x00, 0x00, 0x42, 0x58, 0x50, 0x43,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0xe0, 0xfe,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x01, 0x0c, 0x00, 0x00,
    0x00, 0x00, 0xc0, 0xfe, 0x00, 0x00, 0x00, 0x00,
    0x02, 0x0a, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x02, 0x0a, 0x00, 0x05, 0x05, 0x00,
    0x00, 0x00, 0x0d, 0x00, 0x02, 0x0a, 0x00, 0x09,
    0x09, 0x00, 0x00, 0x00, 0x0d, 0x00, 0x02, 0x0a,
    0x00, 0x0a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x00,
    0x02, 0x0a, 0x00, 0x0b, 0x0b, 0x00, 0x00, 0x00,
    0x0d, 0x00, 0x04, 0x06, 0xff, 0x00, 0x00, 0x01,
};

static void discovered_q35_routes(void) {
    struct madt m;
    assert(q35_madt(qemu_madt, sizeof qemu_madt, &m));
    assert(m.local == 0xfee00000 && m.io == 0xfec00000);
    assert(m.cpu_id == 0 && m.io_id == 0 && m.first_gsi == 0);
    assert(m.isa[0].gsi == 2 && m.isa[0].flags == 0);
    assert(m.isa[1].gsi == 1 && m.isa[1].flags == 0);
    assert(m.isa[4].gsi == 4 && m.isa[4].flags == 0);
    assert(m.isa[9].gsi == 9 && m.isa[9].flags == 0x8000);
    assert(m.lint == 1 && m.nmi_flags == 0);
}

enum { HEADER = 44 };

static void seal(uint8_t *table, uint32_t bytes) {
    memcpy(table + 4, &bytes, sizeof bytes);
    uint8_t sum = 0;
    for (uint32_t i = 0; i < bytes; ++i) sum += table[i];
    table[9] -= sum;
}

static const uint8_t moved_records[] = {
    4, 6, 7, 3, 0, 0,                              // UID 7, active-low edge NMI on LINT0
    5, 12, 0, 0, 0, 0x10, 0x11, 0xda, 0, 0, 0, 0, // 64-bit local APIC address override
    2, 10, 0, 0, 2, 0, 0, 0, 0, 0,                // PIT moves to GSI2
    2, 10, 0, 1, 18, 0, 0, 0, 5, 0,               // Keyboard, high edge on GSI18
    2, 10, 0, 4, 21, 0, 0, 0, 15, 0,              // COM1, low level on GSI21
    1, 12, 6, 0, 0, 0x10, 0xc0, 0xfe, 2, 0, 0, 0, // I/O APIC starts at GSI2
    0, 8, 7, 0x31, 1, 0, 0, 0,                    // ACPI UID 7 is APIC ID 0x31
};

static struct madt moved_layout(void) {
    uint8_t table[HEADER + sizeof moved_records];
    memcpy(table, qemu_madt, HEADER);
    memcpy(table + HEADER, moved_records, sizeof moved_records);
    seal(table, sizeof table);

    struct madt m;
    assert(q35_madt(table, sizeof table, &m));
    return m;
}

static void relocated_q35_routes(void) {
    struct madt m = moved_layout();
    assert(m.local == 0xda111000ULL && m.io == 0xfec01000);
    assert(m.cpu_id == 0x31 && m.io_id == 6 && m.first_gsi == 2);
    assert(m.isa[1].gsi == 18 && m.isa[1].flags == 0);
    assert(m.isa[4].gsi == 21 && m.isa[4].flags == 0xa000);
    assert(m.lint == 0 && m.nmi_flags == 0x2000);
    struct bar_limits limits = {.ecam = {0xb0000000, 1ULL << 28}};
    assert(q35_apic_pages(&limits, &m) && xapic_mode(&m, 0x31, 0xda111900));
    unsigned pins = apic_pins(&m, 0x31000000, 0x50014, 6u << 24, 0x130020);
    struct binding route;
    struct console_resources console = {.irq = COM1_IRQ, .check_gsi = true};
    // SPCR may additionally promise a particular APIC input. It
    // cannot override a conflicting source mapping from the MADT.
    assert(!input_binding(&m, pins, UART_INPUT, &console, &route));
    console.check_gsi = false;
    assert(input_binding(&m, pins, UART_INPUT, &console, &route));
    assert(route.index == 0x36 && route.entry == 0xa044 && route.destination == 0x31000000);
    assert(input_binding(&m, pins, KEY_INPUT, &console, &route));
    assert(route.index == 0x30 && route.entry == 0x41);
}

static void measured_pin_width(void) {
    struct madt m = moved_layout();
    unsigned pin = 99;
    assert(q35_pin(&m, 20, 4, &pin) && pin == 19);
    assert(q35_pin(&m, 20, 1, &pin) && pin == 16);
    assert(q35_pin(&m, 20, 0, &pin) && pin == 0);

    // The keyboard would fit a width of 19, but the COM1 override would
    // not. A contradictory override prevents any route from being used.
    pin = 99;
    assert(!q35_pin(&m, 19, 1, &pin) && pin == 99);
    assert(!q35_pin(&m, 20, 2, &pin) && pin == 99);
    assert(!q35_pin(&m, 0, 1, &pin) && pin == 99);
    assert(!q35_pin(&m, 121, 1, &pin) && pin == 99);
}

static void refused(const uint8_t *table, size_t bytes) {
    struct madt m = {.local = 0x1234, .io = 0x5678};
    assert(!q35_madt(table, bytes, &m));
    assert(m.local == 0x1234 && m.io == 0x5678);
}

static void contradictory_tables(void) {
    enum { CPU = 44, IO = 52, ISO0 = 64, ISO5 = 74, NMI = 114 };
    uint8_t table[sizeof qemu_madt + 12];

    for (size_t bytes = 0; bytes < sizeof qemu_madt; ++bytes) refused(qemu_madt, bytes);
    memcpy(table, qemu_madt, sizeof qemu_madt);
    table[9] ^= 1;
    refused(table, sizeof qemu_madt);
    seal(table, NMI);
    refused(table, NMI);

    // Reseal each edit so structural checks are tested independently of
    // the ACPI checksum. The table never gets to publish a partial route.
    const struct {
        unsigned offset;
        uint8_t value;
    } edits[] = {
        {8, 0}, {40, 0}, {40, 3},                        // Unsupported revision or PIC flags
        {36, 1}, {CPU, 9}, {CPU + 1, 0},                 // Alignment, x2APIC and record length
        {CPU + 3, 0xff}, {CPU + 4, 0}, {CPU + 4, 3},    // Broadcast ID or CPU not ready
        {IO + 3, 1}, {IO + 4, 1},                      // Reserved byte and unaligned page
        {IO + 6, 0xe0},                                 // Same register page as the local APIC
        {ISO0 + 2, 1}, {ISO0 + 3, 2}, {ISO0 + 3, 16},  // Non-ISA source or reserved/absent IRQ
        {ISO0 + 4, 1}, {ISO5 + 4, 2},                  // GSI shared with an implicit or explicit route
        {ISO0 + 8, 2}, {ISO0 + 8, 8}, {ISO0 + 9, 1},   // Reserved polarity, trigger, and flag bits
        {NMI + 2, 1}, {NMI + 3, 12}, {NMI + 5, 2},     // Wrong CPU, level-triggered NMI, unknown LINT
        {IO + 8, 3},                                    // GSI2 override lies before the I/O APIC range
    };
    for (size_t i = 0; i < sizeof edits / sizeof *edits; ++i) {
        memcpy(table, qemu_madt, sizeof qemu_madt);
        table[edits[i].offset] = edits[i].value;
        seal(table, sizeof qemu_madt);
        refused(table, sizeof qemu_madt);
    }

    const unsigned duplicates[] = {CPU, IO, ISO0, NMI};
    for (size_t i = 0; i < sizeof duplicates / sizeof *duplicates; ++i) {
        unsigned at = duplicates[i], bytes = qemu_madt[at + 1];
        memcpy(table, qemu_madt, sizeof qemu_madt);
        memcpy(table + sizeof qemu_madt, qemu_madt + at, bytes);
        seal(table, sizeof qemu_madt + bytes);
        refused(table, sizeof qemu_madt + bytes);
    }
}

int main(void) {
    discovered_q35_routes();
    relocated_q35_routes();
    measured_pin_width();
    contradictory_tables();
}
