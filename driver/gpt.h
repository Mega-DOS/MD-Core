// driver/gpt.h  |  Bound the primary GPT array before reading any entry.
//
// Unaligned little-endian bytes from a 512-byte sector. The monitor also
// checks CRCs and identities after retirement. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "nvme.h"
#include <stdbool.h>

struct gpt_geometry {
    uint64_t lba;
    uint32_t bytes, count, stride;
};

struct gpt_partition {
    const uint8_t *disk_guid, *guid;
    uint64_t first, sectors;
};

// Pointers in the decoded result borrow the retired report.
bool gpt_esp(const struct nvme_report *, uint32_t number, struct gpt_partition *);

static inline uint32_t gpt_u32(const uint8_t *p) {
    return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint64_t gpt_u64(const uint8_t *p) {
    return gpt_u32(p) | ((uint64_t)gpt_u32(p + 4) << 32);
}

static inline bool gpt_array(const uint8_t *h, uint64_t blocks, struct gpt_geometry *out) {
    // Revision 1.0, primary header at LBA 1, alternate at the final LBA.
    // Reject unknown extensions rather than interpreting a prefix as 1.0.
    if (blocks < 3 || gpt_u64(h) != 0x5452415020494645ULL
        || gpt_u32(h + 8) != 0x10000 || gpt_u32(h + 12) != 92 || gpt_u32(h + 20)
        || gpt_u64(h + 24) != 1 || gpt_u64(h + 32) != blocks - 1) return false;
    // The bounded report holds the UEFI minimum 16 KiB. An entry can
    // occupy several 128-byte units. Widen before multiplying.
    uint32_t count = gpt_u32(h + 80), stride = gpt_u32(h + 84);
    uint64_t bytes = (uint64_t)count * stride;
    if (stride < 128 || (stride & (stride - 1)) || bytes != GPT_MAX_BYTES) return false;
    uint64_t first = gpt_u64(h + 40), last = gpt_u64(h + 48), table = gpt_u64(h + 72);
    // Leave room for both arrays outside the inclusive usable interval.
    if (first > last || last >= blocks - 1 || table < 2 || table > first
        || bytes / 512 > first - table || bytes / 512 > blocks - 2 - last) return false;
    *out = (struct gpt_geometry){table, (uint32_t)bytes, count, stride};
    return true;
}
