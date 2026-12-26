// hal/tests/test_resources.c  |  Exercise the Q35 firmware resource contract.
//
// Host fixtures pass bounded ACPI bytes through the production parser.
// See ../docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "../q35/resources.h"
#include <assert.h>
#include <string.h>

static void missing_descriptions_use_board_defaults(void) {
    struct console_resources r;
    assert(q35_resources(NULL, 0, NULL, 0, &r));
    assert(r.port == 0x3f8 && r.clock == 1843200 && r.irq == 4);
    assert(r.reset == 6 && !r.keyboard);
}

// FADT from the pinned Q35 firmware capture. The i8042-disabled capture
// changes the Boot Architecture field at 109 from 2 to 0 and reseals it.
static const uint8_t q35_fadt[] = {
    0x46, 0x41, 0x43, 0x50, 0xf4, 0x00, 0x00, 0x00, 0x03, 0x8a, 0x42, 0x4f,
    0x43, 0x48, 0x53, 0x20, 0x42, 0x58, 0x50, 0x43, 0x20, 0x20, 0x20, 0x20,
    0x01, 0x00, 0x00, 0x00, 0x42, 0x58, 0x50, 0x43, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x40, 0xec, 0x07, 0x00, 0x10, 0xe6, 0x07, 0x01, 0x00, 0x09, 0x00,
    0xb2, 0x00, 0x00, 0x00, 0x02, 0x03, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x04, 0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x08, 0x06, 0x00, 0x00, 0x20, 0x06, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x04, 0x02, 0x00, 0x04, 0x10, 0x00, 0x00, 0x00,
    0xff, 0x0f, 0xff, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x32, 0x02, 0x00, 0x00, 0xa5, 0x84, 0x00, 0x00, 0x01, 0x08, 0x00, 0x00,
    0xf9, 0x0c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0f, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0xe6, 0x07,
    0x00, 0x00, 0x00, 0x00, 0x01, 0x20, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x01, 0x10, 0x00, 0x00, 0x04, 0x06, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x01, 0x20, 0x00, 0x00, 0x08, 0x06, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x01, 0x80, 0x00, 0x00, 0x20, 0x06, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,
};

static void seal(uint8_t *table, size_t bytes) {
    uint8_t sum = 0;
    for (size_t i = 0; i < bytes; ++i) sum += table[i];
    table[9] -= sum;
}

static void q35_fadt_binds_keyboard_and_reset(void) {
    struct console_resources r;
    assert(q35_resources(q35_fadt, sizeof q35_fadt, NULL, 0, &r));
    assert(r.keyboard && r.reset == 0x0f);

    uint8_t without_keys[sizeof q35_fadt];
    memcpy(without_keys, q35_fadt, sizeof without_keys);
    without_keys[109] = 0;
    seal(without_keys, sizeof without_keys);
    assert(q35_resources(without_keys, sizeof without_keys, NULL, 0, &r));
    assert(!r.keyboard && r.reset == 0x0f);
}

// Legacy non-PCI COM1, both interrupt controllers, 115200 baud and
// no flow control. Revision 3 reuses the last dword for the UART clock.
static const uint8_t q35_spcr[80] = {
    'S', 'P', 'C', 'R', 80, 0, 0, 0, 2,
    [40] = 1, 8, 0, 0, 0xf8, 3,
    [52] = 3, 4, 4,
    [58] = 7, 0, 1,
    [64] = 0xff, 0xff, 0xff, 0xff,
};

static void spcr_confirms_designated_com1(void) {
    uint8_t table[sizeof q35_spcr];
    memcpy(table, q35_spcr, sizeof table);
    seal(table, sizeof table);

    struct console_resources r;
    assert(q35_resources(q35_fadt, sizeof q35_fadt, table, sizeof table, &r));
    assert(r.port == 0x3f8 && r.clock == 1843200 && r.irq == 4 && r.check_gsi);
    assert(r.keyboard && r.reset == 0x0f);

    table[8] = 3;
    table[43] = 1; // Explicit byte access gives the same spacing.
    table[52] = 1; // PIC only, so the GSI field is unused.
    table[54] = 0;
    table[76] = 0x00;
    table[77] = 0x20;
    table[78] = 0x1c; // 1,843,200 Hz.
    seal(table, sizeof table);
    assert(q35_resources(NULL, 0, table, sizeof table, &r));
    assert(r.clock == 1843200 && !r.check_gsi);
}

static void refuses(const uint8_t *fadt, size_t fadt_bytes,
                    const uint8_t *spcr, size_t spcr_bytes) {
    struct console_resources r = {
        .port = 1, .clock = 2, .irq = 3, .reset = 4, .keyboard = true, .check_gsi = true,
    };
    assert(!q35_resources(fadt, fadt_bytes, spcr, spcr_bytes, &r));
    assert(r.port == 1 && r.clock == 2 && r.irq == 3 && r.reset == 4);
    assert(r.keyboard && r.check_gsi);
}

static void missing_reset_support_uses_board_register(void) {
    uint8_t table[sizeof q35_fadt];
    memcpy(table, q35_fadt, sizeof table);
    table[113] &= 0xfb; // RESET_REG_SUP is bit 10 of the FADT flags.
    table[120] = 0x64;   // GAS is unused without RESET_REG_SUP.
    seal(table, sizeof table);

    struct console_resources r;
    assert(q35_resources(table, sizeof table, NULL, 0, &r));
    assert(r.reset == 6 && r.keyboard);
}

static void invalid_table_extents_and_checksums(void) {
    uint8_t fadt[sizeof q35_fadt], spcr[sizeof q35_spcr];
    memcpy(fadt, q35_fadt, sizeof fadt);
    memcpy(spcr, q35_spcr, sizeof spcr);
    seal(spcr, sizeof spcr);
    refuses(NULL, 1, NULL, 0);
    refuses(q35_fadt, 0, NULL, 0);
    refuses(q35_fadt, 35, NULL, 0);
    refuses(q35_fadt, sizeof q35_fadt - 1, NULL, 0);
    refuses(q35_fadt, sizeof q35_fadt, NULL, 1);
    refuses(q35_fadt, sizeof q35_fadt, spcr, 0);
    refuses(q35_fadt, sizeof q35_fadt, spcr, sizeof spcr - 1);

    fadt[9] ^= 1;
    refuses(fadt, sizeof fadt, NULL, 0);
    spcr[9] ^= 1;
    refuses(q35_fadt, sizeof q35_fadt, spcr, sizeof spcr);

    fadt[4]--;
    seal(fadt, sizeof fadt);
    refuses(fadt, sizeof fadt, NULL, 0);
    spcr[4]--;
    seal(spcr, sizeof spcr);
    refuses(q35_fadt, sizeof q35_fadt, spcr, sizeof spcr);
}

struct change { unsigned offset; uint8_t value; };

static void unsupported_fadt_profiles(void) {
    const struct change variants[] = {
        {0, 'X'},        // Different ACPI table.
        {8, 6},          // Different FADT revision.
        {110, 0x80},     // Reserved IA-PC Boot Architecture bit.
        {114, 0x10},     // Hardware-reduced ACPI, incompatible with this profile.
        {116, 0},        // Memory-mapped reset.
        {117, 16},       // 16-bit reset register.
        {118, 1},        // Bit offset inside a reset register.
        {119, 2},        // Word I/O reset access.
        {120, 0xf8},     // Another reset register.
        {127, 1},        // High address bits of the reset GAS.
        {128, 0x02},     // CF9 value lacks the reset bit.
        {128, 0xff},     // CF9 value outside the supported reset commands.
    };
    for (size_t i = 0; i < sizeof variants / sizeof variants[0]; ++i) {
        uint8_t table[sizeof q35_fadt];
        memcpy(table, q35_fadt, sizeof table);
        table[variants[i].offset] = variants[i].value;
        seal(table, sizeof table);
        refuses(table, sizeof table, NULL, 0);
    }
}

static void conflicting_spcr_profiles(void) {
    const struct change variants[] = {
        {0, 'X'},        // Different ACPI table.
        {8, 4},          // Unsupported variable extent and namespace.
        {36, 1},         // 16450-compatible device.
        {40, 0},         // MMIO UART.
        {41, 32},        // 32-bit register width.
        {42, 1},         // Bit offset within a register.
        {43, 3},         // Dword access.
        {44, 0xf9},      // Different I/O port.
        {51, 1},         // High address bits of the UART GAS.
        {52, 0},         // Polled only.
        {53, 3},         // Different ISA source IRQ.
        {54, 18},        // Conflicting GSI for the advertised I/O APIC route.
        {58, 6},         // 57600 baud.
        {59, 1},         // Parity.
        {60, 2},         // Two stop bits.
        {61, 4},         // XON/XOFF breaks binary transparency.
        {62, 4},         // Unknown terminal protocol.
        {64, 0},         // PCI device identity conflicts with legacy assignment.
        {68, 1},         // Ambiguous PCI bus assignment.
        {76, 1},         // Nonzero reserved byte in revision 2.
    };
    for (size_t i = 0; i < sizeof variants / sizeof variants[0]; ++i) {
        uint8_t table[sizeof q35_spcr];
        memcpy(table, q35_spcr, sizeof table);
        table[variants[i].offset] = variants[i].value;
        seal(table, sizeof table);
        refuses(q35_fadt, sizeof q35_fadt, table, sizeof table);
    }

    uint8_t table[sizeof q35_spcr];
    memcpy(table, q35_spcr, sizeof table);
    table[8] = 3;
    table[76] = 1; // Revision 3 has a clock field. 1 Hz cannot run COM1.
    seal(table, sizeof table);
    refuses(q35_fadt, sizeof q35_fadt, table, sizeof table);
}

int main(void) {
    missing_descriptions_use_board_defaults();
    q35_fadt_binds_keyboard_and_reset();
    spcr_confirms_designated_com1();
    missing_reset_support_uses_board_register();
    invalid_table_extents_and_checksums();
    unsupported_fadt_profiles();
    conflicting_spcr_profiles();
}
