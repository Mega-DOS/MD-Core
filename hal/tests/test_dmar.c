// hal/tests/test_dmar.c  |  Exercise the Q35 DMAR parser with host buffers.
//
// Supply table bytes and discovered PCI functions at the parser seam.
// See ../docs/dma.md for the bus and device assumptions.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../q35/dmar.h"

// Captured from the pinned QEMU guest. Its DRHD describes the
// IOAPIC at ff:00.0, then the host bridge, NVMe, VGA and chipset.
static const uint8_t qemu_dmar[] = {
    0x44, 0x4d, 0x41, 0x52, 0x78, 0x00, 0x00, 0x00,
    0x01, 0x04, 0x42, 0x4f, 0x43, 0x48, 0x53, 0x20,
    0x42, 0x58, 0x50, 0x43, 0x20, 0x20, 0x20, 0x20,
    0x01, 0x00, 0x00, 0x00, 0x42, 0x58, 0x50, 0x43,
    0x01, 0x00, 0x00, 0x00, 0x2f, 0x01, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x48, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0xd9, 0xfe, 0x00, 0x00, 0x00, 0x00,
    0x03, 0x08, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00,
    0x01, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x08, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
    0x01, 0x08, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00,
    0x01, 0x08, 0x00, 0x00, 0x00, 0x00, 0x1f, 0x00,
    0x01, 0x08, 0x00, 0x00, 0x00, 0x00, 0x1f, 0x02,
    0x01, 0x08, 0x00, 0x00, 0x00, 0x00, 0x1f, 0x03,
};

static const struct q35_bus qemu_bus = {
    .peers = {.ecam = {0xb0000000, 1ULL << 28}}, .nvme = {0xd1234000, 0x4000},
    .present.bits = {
        (1ULL << 0) | (1ULL << 8) | (1ULL << 16), 0, 0,
        (1ULL << 56) | (1ULL << 58) | (1ULL << 59),
    }
};

static void qemu_route(void) {
    uint64_t base = 0;
    assert(q35_dmar(qemu_dmar, sizeof qemu_dmar, &qemu_bus, 0x08, &base));
    assert(base == 0xfed90000);
}

enum { HEADER = 48, DRHD = 16 };

static void seal(uint8_t *table, uint32_t bytes) {
    memcpy(table + 4, &bytes, sizeof bytes);
    uint8_t sum = 0;
    for (unsigned i = 0; i < bytes; ++i) sum += table[i];
    table[9] -= sum;
}

static void refused(const uint8_t *table, size_t bytes, const struct q35_bus *bus,
                    uint16_t requester) {
    uint64_t base = UINT64_MAX;
    assert(!q35_dmar(table, bytes, bus, requester, &base));
    assert(base == UINT64_MAX);
}

static void distinct_routes(void) {
    const struct q35_bus functions = {
        .peers = {.ecam = {0xb0000000, 1ULL << 28}}, .nvme = {0xd1234000, 0x4000},
        .present.bits = {1ULL << 16, 0, 1ULL << 48, 0}
    };
    const uint8_t units[] = {
        // VGA is assigned to the first unit.
        0, 0, 24, 0, 0, 0, 0, 0, 0, 0x10, 0xd9, 0xfe, 0, 0, 0, 0,
        1, 8, 0, 0, 0, 0, 2, 0,
        // NVMe occupies slot 22 and belongs to the second unit.
        0, 0, 24, 0, 0, 0, 0, 0, 0, 0x20, 0xd9, 0xfe, 0, 0, 0, 0,
        1, 8, 0, 0, 0, 0, 22, 0,
    };
    uint8_t table[HEADER + sizeof units];
    memcpy(table, qemu_dmar, HEADER);
    memcpy(table + HEADER, units, sizeof units);
    seal(table, sizeof table);

    uint64_t base = 0;
    assert(q35_dmar(table, sizeof table, &functions, 0xb0, &base));
    assert(base == 0xfed92000);

    // A second unit cannot occupy RAM, an NVMe BAR or a chipset page,
    // even if its only explicit scope is a different PCI function.
    const uint64_t conflicts[] = {0x200000, 0xd1234000, 0xfec00000, 0xb0000000};
    for (unsigned i = 0; i < sizeof conflicts / sizeof *conflicts; ++i) {
        memcpy(table + HEADER + 8, &conflicts[i], 8);
        seal(table, sizeof table);
        refused(table, sizeof table, &functions, 0xb0);
    }
    memcpy(table + HEADER, units, sizeof units);

    // Describing the same requester twice is ambiguous, even if
    // both structures claim otherwise plausible physical addresses.
    table[HEADER + DRHD + 6] = 22;
    seal(table, sizeof table);
    refused(table, sizeof table, &functions, 0xb0);

    // A physical unit may only be described once.
    table[HEADER + DRHD + 6] = 2;
    table[HEADER + 9] = 0x20;
    seal(table, sizeof table);
    refused(table, sizeof table, &functions, 0xb0);
}

static void fallback_route(void) {
    const uint8_t units[] = {
        0, 0, 24, 0, 0, 0, 0, 0, 0, 0x10, 0xd9, 0xfe, 0, 0, 0, 0,
        1, 8, 0, 0, 0, 0, 2, 0,
        0, 0, 24, 0, 1, 0, 0, 0, 0, 0x30, 0xd9, 0xfe, 0, 0, 0, 0,
        3, 8, 0, 0, 0, 0xff, 0, 0,
    };
    enum { UNIT = 24 };
    uint8_t table[HEADER + sizeof units];
    memcpy(table, qemu_dmar, HEADER);
    memcpy(table + HEADER, units, sizeof units);
    seal(table, sizeof table);
    uint64_t base = 0;
    assert(q35_dmar(table, sizeof table, &qemu_bus, 0x08, &base));
    assert(base == 0xfed93000);
    assert(q35_dmar(table, sizeof table, &qemu_bus, 0x10, &base));
    assert(base == 0xfed91000);

    // Even a missing explicit route must be covered by a unit.
    seal(table, HEADER + UNIT);
    refused(table, HEADER + UNIT, &qemu_bus, 0x08);

    // The fallback may omit the IOAPIC scope.
    table[HEADER + UNIT + 2] = DRHD;
    seal(table, HEADER + UNIT + DRHD);
    assert(q35_dmar(table, HEADER + UNIT + DRHD, &qemu_bus, 0x08, &base));
    assert(base == 0xfed93000);

    // An include-all DRHD must come after every other segment 0 unit.
    memcpy(table + HEADER, units + UNIT, UNIT);
    memcpy(table + HEADER + UNIT, units, UNIT);
    seal(table, sizeof table);
    refused(table, sizeof table, &qemu_bus, 0x10);

    // The ordered fallback cannot also claim a PCI endpoint scope.
    memcpy(table + HEADER, units, sizeof units);
    const uint8_t endpoint[] = {1, 8, 0, 0, 0, 0, 1, 0};
    memcpy(table + HEADER + UNIT + DRHD, endpoint, sizeof endpoint);
    seal(table, sizeof table);
    refused(table, sizeof table, &qemu_bus, 0x08);
}

static void incompatible_table(void) {
    // Recompute the checksum so each edit must be rejected on its
    // own merits, even when it touches a non-NVMe scope.
    const struct {
        unsigned offset;
        uint8_t value;
    } edits[] = {
        {0, 'X'},             // wrong signature
        {8, 2},               // unsupported table revision
        {36, 30}, {36, 52},   // host width outside 32–52 bits
        {37, 3},              // unsupported x2APIC opt-out flag
        {38, 1}, {47, 1},     // reserved header bytes
        {48, 7},              // unsupported structure type
        {50, 0}, {50, 0xff},  // DRHD length outside the table
        {52, 2},              // unsupported DRHD flag
        {53, 1},              // larger register aperture
        {54, 1},              // different PCI segment
        {56, 1},              // misaligned register base
        {63, 1},              // register base beyond the host width
        {64, 4},              // HPET scope
        {66, 1}, {67, 1},     // reserved scope bytes
        {68, 1},              // unsupported IOAPIC ID
        {69, 0},              // wrong bus for the QEMU IOAPIC scope
        {80, 2},              // PCI sub-hierarchy
        {81, 10},             // path through a bridge
        {84, 1},              // reserved endpoint enumeration ID
        {85, 1},              // endpoint outside the root bus
        {86, 31 + 1},         // device number out of range
        {87, 7 + 1},          // function number out of range
        {94, 3},              // endpoint absent from PCI scan
        {94, 1},              // duplicate endpoint scope
    };
    uint8_t table[sizeof qemu_dmar];
    for (unsigned i = 0; i < sizeof edits / sizeof *edits; ++i) {
        memcpy(table, qemu_dmar, sizeof table);
        table[edits[i].offset] = edits[i].value;
        seal(table, sizeof table);
        refused(table, sizeof table, &qemu_bus, 0x08);
    }
    memcpy(table, qemu_dmar, sizeof table);
    memset(table + HEADER + 8, 0, 8);
    seal(table, sizeof table);
    refused(table, sizeof table, &qemu_bus, 0x08);
    memcpy(table, qemu_dmar, sizeof table);
    table[9]++;
    refused(table, sizeof table, &qemu_bus, 0x08);

    refused(qemu_dmar, sizeof qemu_dmar, &qemu_bus, 0x00);
    refused(qemu_dmar, sizeof qemu_dmar, &qemu_bus, 0x09);
    refused(qemu_dmar, sizeof qemu_dmar, &qemu_bus, 0x108);
    refused(qemu_dmar, sizeof qemu_dmar, &qemu_bus, 0xf8);
    refused(qemu_dmar, sizeof qemu_dmar, &qemu_bus, 0x18);
}

static void incomplete_table(void) {
    uint8_t truncated[sizeof qemu_dmar];
    for (size_t bytes = 0; bytes < sizeof qemu_dmar; ++bytes) {
        // End the available bytes at the edge of the array so
        // sanitizers can detect actual out-of-bounds reads.
        uint8_t *start = truncated + sizeof truncated - bytes;
        memcpy(start, qemu_dmar, bytes);
        refused(start, bytes, &qemu_bus, 0x08);
    }
    // A shorter, checksum-valid replacement must not silently drop a
    // trailing reservation from the exact extent recorded at discovery.
    memcpy(truncated, qemu_dmar, sizeof truncated);
    truncated[HEADER + 2] -= 8;
    seal(truncated, sizeof truncated - 8);
    refused(truncated, sizeof truncated, &qemu_bus, 0x08);

    // The retained span and DMAR header agree, but the last scope
    // extends beyond the DRHD's new length.
    memcpy(truncated, qemu_dmar, sizeof truncated - 1);
    truncated[HEADER + 2]--;
    seal(truncated, sizeof truncated - 1);
    refused(truncated, sizeof truncated - 1, &qemu_bus, 0x08);
}

static void reservation(void) {
    // A covering DRHD does not override an RMRR that would
    // require the requester to retain another DMA mapping.
    const uint8_t rmrr[] = {
        1, 0, 32, 0, 0, 0, 0, 0,
        0, 0, 0xb0, 0x07, 0, 0, 0, 0,
        0xff, 0x0f, 0xb0, 0x07, 0, 0, 0, 0,
        1, 8, 0, 0, 0, 0, 1, 0,
    };
    uint8_t table[sizeof qemu_dmar + sizeof rmrr];
    memcpy(table, qemu_dmar, sizeof qemu_dmar);
    memcpy(table + sizeof qemu_dmar, rmrr, sizeof rmrr);
    seal(table, sizeof table);
    refused(table, sizeof table, &qemu_bus, 0x08);
}

int main(void) {
    qemu_route();
    distinct_routes();
    fallback_route();
    incomplete_table();
    reservation();
    incompatible_table();
    puts("Q35 DMAR routes passed");
}
