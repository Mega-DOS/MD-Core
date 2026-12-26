// hal/q35/discovery.c  |  Establish the physical Q35 layout before takeover.
//
// Firmware still maps retained low RAM. Nothing here calls firmware or
// installs a device mapping. See ../docs/README.md for the boot lifetime.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "discovery.h"
#include "board.h"
#include "../../boot/map.h"

enum { ECAM_BYTES = 256 * 1024 * 1024 };

// Tables can be unaligned. Copy little-endian fields only after checking
// the containing byte range. Both this port and its host tests are LE.
static uint32_t read_le32(const uint8_t *p) {
    uint32_t value;
    __builtin_memcpy_inline(&value, p, sizeof value);
    return value;
}

static uint64_t read_le64(const uint8_t *p) {
    uint64_t value;
    __builtin_memcpy_inline(&value, p, sizeof value);
    return value;
}

static bool checksum(const uint8_t *p, unsigned length) {
    uint8_t sum = 0;
    for (unsigned i = 0; i < length; ++i) sum += p[i];
    return !sum;
}

static const uint8_t *retained(const struct handoff *boot, uintptr_t bias,
                               uint64_t address, unsigned length) {
    if (!address || length > RAM_BYTES || address > RAM_BYTES - length
        || bias > UINTPTR_MAX - RAM_BYTES || !map_confirms(boot, address, length, ACPI_TABLE))
        return NULL;
    return (const uint8_t *)(bias + address);
}

enum { HEADER = 36, MAX_CHILDREN = 32, MAX_TABLE = 65536 };

// Standard ACPI headers carry their byte count at +4. A header fitting
// is not evidence that the rest lies in the same retained allocation.
static const uint8_t *table(const struct handoff *boot, uintptr_t bias, uint64_t address) {
    const uint8_t *p = retained(boot, bias, address, HEADER);
    if (!p) return NULL;
    unsigned size = read_le32(p + 4);
    if (size < HEADER || size > MAX_TABLE || !retained(boot, bias, address, size)
        || !checksum(p, size)) return NULL;
    return p;
}

static bool acpi_agrees(const struct handoff *boot, uintptr_t bias, uint64_t base,
                        struct span *dmar) {
    // ACPI 2+ root. Check the original 20 bytes and the extended record
    // separately. The XSDT address at +24 is physical, not a UEFI handle.
    uint64_t root = boot->platform_table;
    const uint8_t *r = retained(boot, bias, root, 36);
    // This pointer comes from the EFI configuration table. The 16-byte
    // alignment used to scan legacy BIOS memory does not apply here.
    // RSDP revision 2 (byte 15) ends in three reserved zero bytes.
    // XSDT and MCFG both use standard header revision 1 at offset 8.
    if (!r || read_le64(r) != 0x2052545020445352ULL /* RSD PTR */
        || r[15] != 2 || r[33] || r[34] || r[35] || !checksum(r, 20)
        || read_le32(r + 20) != 36 || !checksum(r, 36)) return false;
    uint64_t directory = read_le64(r + 24);
    const uint8_t *x = table(boot, bias, directory);
    if (!x || x[8] != 1 || read_le32(x) != 0x54445358 /* XSDT */) return false;
    unsigned bytes = read_le32(x + 4) - HEADER;
    if (bytes % 8 || bytes / 8 > MAX_CHILDREN) return false;

    // Keep every table distinct. Only this bounded local list of numeric
    // ranges survives between entries. No pointer escapes this walk.
    struct span seen[MAX_CHILDREN + 2];
    seen[0] = (struct span){root, 36};
    bool found = false;
    for (unsigned i = 1; i <= 1 + bytes / 8; ++i) {
        uint64_t start = i == 1 ? directory : read_le64(x + HEADER + (i - 2) * 8);
        const uint8_t *p = i == 1 ? x : table(boot, bias, start);
        if (!p) return false;
        unsigned length = read_le32(p + 4);
        for (unsigned j = 0; j < i; ++j)
            if (start < seen[j].base + seen[j].bytes && seen[j].base < start + length)
                return false;
        seen[i] = (struct span){start, length};
        // The requester is unknown until PCI containment. Keep only
        // the retained extent. A missing unit has its own STOP reason.
        if (read_le32(p) == 0x52414d44 /* DMAR */) {
            if (dmar->bytes) return false;
            *dmar = seen[i];
        }
        if (read_le32(p) != 0x4746434d /* MCFG */) continue;
        // Exactly one 16-byte allocation after the eight reserved bytes.
        // Segment 0, first bus 0 and last bus 255 form one LE dword.
        if (found || length != 60 || p[8] != 1 || read_le64(p + 36) || read_le64(p + 44) != base
            || read_le32(p + 52) != 0xff000000 || read_le32(p + 56)) return false;
        found = true;
    }
    return found;
}

const char *q35_memory(const struct handoff *boot, uint64_t record, uint64_t installed,
                       uint64_t pciexbar, uintptr_t bias, struct machine *state) {
    // PCIEXBAR bit 0 enables decoding. Length bits 2:1 must be 00
    // (one MiB per bus for all 256 buses). Reject reserved bits, high
    // addresses and overlap with the PC interrupt and flash area.
    uint64_t base = pciexbar & ~1ULL;
    if (!(pciexbar & 1) || base % ECAM_BYTES || base < RAM_BYTES
        || base > IO_APIC - ECAM_BYTES) return "Q35 PCIEXBAR";
    // One bootstrap CPU, once per boot. Static backing avoids a runtime
    // library clear before the kernel has its own page tables.
    static struct memory_profile profile = {
        .holes = {{0xa0000, 0x60000}},
        .devices = {{0, ECAM_BYTES}, {0xffc00000, 0x400000}}
    };
    profile.banks[0] = (struct span){0, installed};
    profile.devices[0].base = base;
    struct ledger sum;
    if (!memory_account(boot, record, &profile, &sum)) return "memory map";
    struct span flash = profile.devices[1];
    if (!map_confirms(boot, base, ECAM_BYTES, RESERVED_WINDOW)
        || !map_confirms(boot, flash.base, flash.bytes, MMIO_WINDOW)) return "Q35 reservations";
    struct span dmar = {0};
    if (!acpi_agrees(boot, bias, base, &dmar)) return "Q35 ACPI/MCFG";
    state->dmar = dmar;
    state->memory = sum;
    state->ecam = profile.devices[0];
    return NULL;
}
