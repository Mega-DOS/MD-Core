// hal/q35/msix.c  |  Keep the controller's MSI-X state out of its driver grant.
//
// Interpret a conventional PCI configuration snapshot from the Q35 NVMe
// function. See ../docs/driver-dma.md for the live checks and mappings.
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "msix.h"
#include "board.h"
#include "../../boot/stage0.h"

enum {
    PCI_CONFIG_BYTES = 256, PCI_HEADER_BYTES = 0x40,
    CAP_LIST_STATUS = 1 << 20, INTX_DISABLE = 1 << 10,
    PM_CAP = 0x01, MSI_CAP = 0x05, PCIE_CAP = 0x10, MSIX_CAP = 0x11
};

static unsigned capability_size(unsigned id, uint16_t control) {
    switch (id) {
    case PM_CAP:
        return 8;
    case MSI_CAP: {
        enum { MSI_ALLOWED = 0x01fe, MSI_64BIT = 0x80, MSI_VECTOR_MASKING = 0x100 };
        unsigned capable = (control >> 1) & 7, configured = (control >> 4) & 7;
        if ((control & ~MSI_ALLOWED) || capable > 5 || configured > capable) return 0;
        // The 64-bit format adds an address dword. Per-vector masking
        // adds a dword each for the mask and pending bits.
        return 12 + ((control & MSI_64BIT) ? 4 : 0) + ((control & MSI_VECTOR_MASKING) ? 8 : 0);
    }
    case PCIE_CAP:
        // QEMU uses a 0x3c-byte v2 capability for both endpoint types.
        // Bits 3:0 are the version, 7:4 the type, and 8 the slot flag.
        return (control & 0x1ff) == 0x02 || (control & 0x1ff) == 0x92 ? 0x3c : 0;
    case MSIX_CAP:
        // Bit 14 can mask all vectors, but bit 15 must still be clear.
        // Bits 13:11 are reserved. Bits 10:0 encode the table size.
        return control & 0xb800 ? 0 : 12;
    default:
        // There is no generic length field for PCI capabilities.
        return 0;
    }
}

static bool private_ranges(struct msix_layout layout, uint64_t bar_bytes) {
    enum { BIR_MASK = 7, FIRST_PRIVATE = NVME_REGISTER_PAGES * PAGE };
    if ((layout.table | layout.pba) & BIR_MASK) return false;
    if (layout.table < FIRST_PRIVATE || layout.pba < FIRST_PRIVATE) return false;

    // Each vector has a 16-byte table entry and one pending bit. The PBA
    // is accessed in 64-bit words, including the final partial word. Widen
    // first so an interval crossing the 32-bit offset limit cannot wrap.
    uint64_t table_end = (uint64_t)layout.table + 16 * layout.vectors;
    uint64_t pba_end = (uint64_t)layout.pba + 8 * ((layout.vectors + 63) / 64);
    const uint64_t offset_limit = 1ULL << 32;
    return table_end <= bar_bytes && pba_end <= bar_bytes
        && table_end <= offset_limit && pba_end <= offset_limit
        && (table_end <= layout.pba || pba_end <= layout.table);
}

bool q35_msix(const uint32_t config[64], uint64_t bar_bytes, struct msix_layout *result) {
    const uint32_t poll_only = CAP_LIST_STATUS | INTX_DISABLE;
    if ((config[0x04 / 4] & poll_only) != poll_only || (config[0x0c / 4] & 0x007f0000))
        return false;
    unsigned offset = (uint8_t)config[0x34 / 4];
    uint64_t occupied = 0;
    uint32_t seen_ids = 0;
    struct msix_layout layout;
    layout.capability = 0;
    while (offset) {
        if (offset < PCI_HEADER_BYTES || offset % 4) return false;
        uint32_t header = config[offset / 4];
        unsigned id = (uint8_t)header;
        unsigned bytes = capability_size(id, header >> 16);
        if (!bytes || bytes > PCI_CONFIG_BYTES - offset || (seen_ids & (1u << id))) return false;
        seen_ids |= 1u << id;
        // Mark the entire capability, so backward pointers are allowed
        // while loops and links into another capability fail closed.
        uint64_t span = ((1ULL << (bytes / 4)) - 1) << (offset / 4);
        if (occupied & span) return false;
        occupied |= span;
        // PMCSR bit 8 enables wake events and bits 1:0 select power state.
        // Leave the controller in D0 with wake events disabled.
        if (id == PM_CAP && (config[(offset + 4) / 4] & 0x103)) return false;
        if (id == MSIX_CAP) {
            layout.table = config[(offset + 4) / 4];
            layout.pba = config[(offset + 8) / 4];
            layout.vectors = ((header >> 16) & 0x7ff) + 1;
            layout.capability = offset;
        }
        offset = (uint8_t)(header >> 8);
    }
    if (!layout.capability || !private_ranges(layout, bar_bytes)) return false;
    *result = layout;
    return true;
}
