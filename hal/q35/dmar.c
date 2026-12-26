// hal/q35/dmar.c  |  Validate VT-d firmware routing against Q35 discovery.
//
// The caller has checked that the table is retained and its PCI topology
// is supported. This parser performs no MMIO. See ../docs/dma.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "dmar.h"

enum { DMAR_HEADER = 48, MAX_DMAR_BYTES = 65536, DRHD_HEADER = 16, DEVICE_SCOPE = 8 };
enum { INTR_REMAP = 1, INCLUDE_PCI_ALL = 1, PCI_ENDPOINT = 1, IOAPIC = 3 };

// ACPI fields can be unaligned. As in board discovery, the guest and
// host fixture run little-endian, so a byte copy can load them safely.
static uint16_t read_le16(const uint8_t *p) {
    uint16_t value;
    __builtin_memcpy_inline(&value, p, sizeof value);
    return value;
}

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

static uint64_t function_bit(unsigned fn) {
    return 1ULL << (fn % 64);
}

bool q35_dmar(const uint8_t *table, size_t bytes, const uint64_t present[4],
              uint16_t requester, uint64_t *base) {
    if (bytes < DMAR_HEADER || read_le32(table) != 0x52414d44 /* DMAR */ || table[8] != 1)
        return false;
    unsigned length = read_le32(table + 4);
    // The first 36 bytes are the ordinary ACPI header. DMAR adds
    // the host address width minus one, flags and ten reserved bytes.
    unsigned width = table[36] + 1;
    if (length < DMAR_HEADER + DRHD_HEADER || length > bytes || length > MAX_DMAR_BYTES
        || width < 32 || width > 52) return false;
    // Interrupt-remapping support is informational on the polled
    // path. The other DMAR flags and reserved fields are unsupported.
    if ((table[37] & ~INTR_REMAP) || read_le16(table + 38) || read_le64(table + 40))
        return false;
    uint8_t sum = 0;
    for (unsigned i = 0; i < length; ++i) sum += table[i];
    if (sum) return false;

    // Only a present function zero in slots 1–30 can be the
    // requester for the NVMe controller on this root bus.
    if (requester < 0x08 || requester > 0xf0 || requester % 8
        || !(present[requester / 64] & function_bit(requester))) return false;

    uint64_t seen[4] = {0};
    uint64_t selected = 0;
    bool ioapic = false;
    for (unsigned at = DMAR_HEADER; at < length;) {
        if (length - at < DRHD_HEADER) return false;
        const uint8_t *unit = table + at;
        unsigned unit_bytes = read_le16(unit + 2);
        // DRHD is type zero. This Q35 path uses a one-page register
        // aperture on segment zero. Reject other types, including RMRR.
        if (read_le16(unit) || unit_bytes < DRHD_HEADER || unit_bytes > length - at
            || (unit[4] & ~INCLUDE_PCI_ALL) || unit[5] || read_le16(unit + 6)) return false;
        // A segment's include-all unit must come last. An explicit
        // unit needs a scope, even when it covers only the IOAPIC.
        bool include_all = unit[4] & INCLUDE_PCI_ALL;
        if (include_all ? unit_bytes != length - at : unit_bytes == DRHD_HEADER) return false;
        uint64_t address = read_le64(unit + 8);
        if (!address || address % 4096 || address >= (1ULL << width)) return false;
        // Earlier lengths are already checked. Each explicit unit
        // consumes at least one unique scope, bounding this walk.
        for (unsigned earlier = DMAR_HEADER; earlier < at;
             earlier += read_le16(table + earlier + 2)) {
            if (read_le64(table + earlier + 8) == address) return false;
        }

        for (unsigned i = DRHD_HEADER; i < unit_bytes; i += DEVICE_SCOPE) {
            // The six-byte scope header must be followed by exactly
            // one device/function pair. A longer path needs a bridge.
            const uint8_t *scope = unit + i;
            if (unit_bytes - i < DEVICE_SCOPE || scope[1] != DEVICE_SCOPE
                || scope[2] || scope[3] || scope[4]) return false;
            // Pinned QEMU describes the IOAPIC with a synthetic
            // requester on bus ff outside the ordinary PCI bitmap.
            if (scope[0] == IOAPIC && scope[5] == 0xff && !scope[6] && !scope[7]) {
                if (ioapic) return false;
                ioapic = true;
                continue;
            }
            // An include-all unit may name an IOAPIC but may not
            // claim explicit endpoints. Those belong to earlier units.
            if (include_all || scope[0] != PCI_ENDPOINT || scope[5] || scope[6] > 31 || scope[7] > 7)
                return false;
            unsigned fn = scope[6] * 8 + scope[7];
            uint64_t bit = function_bit(fn);
            if (!(present[fn / 64] & bit) || (seen[fn / 64] & bit)) return false;
            seen[fn / 64] |= bit;
            if (fn == requester) selected = address;
        }
        if (include_all && !selected) selected = address;
        at += unit_bytes;
    }
    if (!selected) return false;
    *base = selected;
    return true;
}
