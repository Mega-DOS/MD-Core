// hal/q35/dmar.c  |  Validate VT-d firmware routing against Q35 discovery.
//
// The caller has checked that the table is retained and its PCI topology
// is supported. This parser performs no MMIO. See ../docs/dma.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "dmar.h"
#include "acpi.h"

enum { DMAR_HEADER = 48, MAX_DMAR_BYTES = 65536, DRHD_HEADER = 16, DEVICE_SCOPE = 8 };
enum { INTR_REMAP = 1, INCLUDE_PCI_ALL = 1, PCI_ENDPOINT = 1, IOAPIC = 3 };

bool q35_dmar(const uint8_t *table, size_t bytes, const struct q35_bus *bus,
              uint16_t requester, uint64_t *base) {
    if (bytes < DMAR_HEADER || read_le32(table) != 0x52414d44 /* DMAR */ || table[8] != 1)
        return false;
    unsigned length = read_le32(table + 4);
    // The first 36 bytes are the ordinary ACPI header. DMAR adds
    // the host address width minus one, flags and ten reserved bytes.
    unsigned width = table[36] + 1;
    if (length < DMAR_HEADER + DRHD_HEADER || length != bytes || length > MAX_DMAR_BYTES
        || width < 32 || width > 52) return false;
    // Interrupt-remapping support is informational on the polled
    // path. The other DMAR flags and reserved fields are unsupported.
    if ((table[37] & ~INTR_REMAP) || read_le16(table + 38) || read_le64(table + 40))
        return false;
    if (!checksum(table, length)) return false;

    // Only a present function zero in slots 1–30 can be the
    // requester for the NVMe controller on this root bus.
    if (requester < 0x08 || requester > 0xf0 || requester % 8
        || !pci_present(&bus->present, requester)) return false;

    struct pci_functions seen = {0};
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
        // Even a unit serving another endpoint could alias our BAR.
        // Check all ranges before touching any controller register.
        if (address >= (1ULL << width) || !q35_remapper(address, &bus->peers, bus->nvme))
            return false;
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
            if (!pci_present(&bus->present, fn) || pci_present(&seen, fn)) return false;
            pci_mark(&seen, fn);
            if (fn == requester) selected = address;
        }
        if (include_all && !selected) selected = address;
        at += unit_bytes;
    }
    if (!selected) return false;
    *base = selected;
    return true;
}
