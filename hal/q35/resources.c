// hal/q35/resources.c  |  Validate Q35 console and reset firmware evidence.
//
// This parser only reads retained ACPI bytes. The port, UART clock and
// source IRQ belong to Q35. See ../docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "resources.h"
#include "acpi.h"

enum {
    FADT_BYTES = 244, FADT_REVISION = 3, FADT_SIGNATURE = 0x50434146, // FACP
    BOOT_ARCH = 109, FADT_FLAGS = 112, RESET_GAS = 116, RESET_VALUE = 128,
    I8042_PRESENT = 1u << 1, IA_PC_FLAGS = 0x3f,
    RESET_SUPPORTED = 1u << 10, HW_REDUCED = 1u << 20,
    SYSTEM_IO = 1, BYTE_ACCESS = 1,
    FIRMWARE_RESET = 0x0f,
};

static bool byte_io(const uint8_t *gas, uint16_t port) {
    // GAS access size zero leaves the width implicit. An explicit size
    // must also describe one byte at bit offset zero.
    return gas[0] == SYSTEM_IO && gas[1] == 8 && gas[2] == 0
        && gas[3] <= BYTE_ACCESS && read_le64(gas + 4) == port;
}

static bool fadt_resources(const uint8_t *table, size_t bytes, struct console_resources *r) {
    if (!table) return bytes == 0;
    if (bytes != FADT_BYTES || read_le32(table) != FADT_SIGNATURE
        || read_le32(table + 4) != bytes || table[8] != FADT_REVISION
        || !checksum(table, FADT_BYTES)) return false;

    // Only a positive Boot Architecture declaration authorizes the live
    // i8042 probe. The reset GAS is valid only when the FADT flags say so.
    uint16_t architecture = read_le16(table + BOOT_ARCH);
    uint32_t flags = read_le32(table + FADT_FLAGS);
    if ((architecture & ~IA_PC_FLAGS) || (flags & HW_REDUCED)) return false;
    r->keyboard = (architecture & I8042_PRESENT) != 0;
    if (!(flags & RESET_SUPPORTED)) return true;
    uint8_t reset = table[RESET_VALUE];
    if (!byte_io(table + RESET_GAS, RESET_PORT)
        || (reset != FIRMWARE_RESET && reset != EMERGENCY_RESET)) return false;
    r->reset = reset;
    return true;
}

enum {
    SPCR_BYTES = 80, SPCR_SIGNATURE = 0x52435053,
    SPCR_UART = 36, SPCR_GAS = 40, SPCR_INTERRUPT = 52, SPCR_IRQ = 53, SPCR_GSI = 54,
    SPCR_BAUD = 58, SPCR_PARITY = 59, SPCR_STOP = 60, SPCR_FLOW = 61,
    SPCR_TERMINAL = 62, SPCR_LANGUAGE = 63, SPCR_PCI_IDS = 64, SPCR_PCI_LOCATION = 68,
    SPCR_CLOCK = 76,
    FULL_16550 = 0, PIC_INTERRUPT = 1, APIC_INTERRUPT = 2, BAUD_115200 = 7,
    CLOCK_REVISION = 3,
};

static bool spcr_resources(const uint8_t *table, size_t bytes, struct console_resources *r) {
    if (!table) return bytes == 0;
    if (bytes != SPCR_BYTES || read_le32(table) != SPCR_SIGNATURE
        || read_le32(table + 4) != bytes || table[8] < 1 || table[8] > CLOCK_REVISION
        || !checksum(table, SPCR_BYTES)) return false;

    // The full legacy 16550 interface and byte GAS imply consecutive
    // I/O ports. Reserved bytes next to the interface type must be zero.
    if (read_le32(table + SPCR_UART) != FULL_16550 || !byte_io(table + SPCR_GAS, COM1_PORT))
        return false;
    unsigned interrupt = table[SPCR_INTERRUPT];
    bool check_gsi = (interrupt & APIC_INTERRUPT) != 0;
    if ((interrupt != PIC_INTERRUPT && interrupt != (PIC_INTERRUPT | APIC_INTERRUPT))
        || table[SPCR_IRQ] != COM1_IRQ
        || read_le32(table + SPCR_GSI) != (check_gsi ? COM1_IRQ : 0)) return false;

    // Preserve the monitor's raw 115200 8N1 stream and designated legacy
    // device. Baud zero leaves the speed unspecified by this table.
    if ((table[SPCR_BAUD] && table[SPCR_BAUD] != BAUD_115200) || table[SPCR_PARITY]
        || table[SPCR_STOP] != 1 || table[SPCR_FLOW] || table[SPCR_TERMINAL] > 3
        || table[SPCR_LANGUAGE] || read_le32(table + SPCR_PCI_IDS) != UINT32_MAX
        || read_le64(table + SPCR_PCI_LOCATION)) return false;

    uint32_t clock = read_le32(table + SPCR_CLOCK);
    if (clock && (table[8] < CLOCK_REVISION || clock != COM1_CLOCK)) return false;
    r->check_gsi = check_gsi;
    return true;
}

bool q35_resources(const uint8_t *fadt, size_t fadt_bytes,
                   const uint8_t *spcr, size_t spcr_bytes,
                   struct console_resources *out) {
    if (!out) return false;
    struct console_resources r = {
        .port = COM1_PORT, .clock = COM1_CLOCK, .irq = COM1_IRQ,
        .reset = EMERGENCY_RESET,
    };
    if (!fadt_resources(fadt, fadt_bytes, &r) || !spcr_resources(spcr, spcr_bytes, &r)) return false;
    *out = r;
    return true;
}
