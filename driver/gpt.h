// driver/gpt.h  |  Bound the primary GPT array before reading any entry.
//
// Unaligned little-endian bytes from a 512-byte sector. The monitor also
// checks CRCs and identities after retirement. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "nvme.h"
#include <stdbool.h>

static inline uint32_t gpt_u32(const uint8_t *p) {
    uint32_t value;
    __builtin_memcpy_inline(&value, p, sizeof value);
    return value;
}

static inline uint64_t gpt_u64(const uint8_t *p) {
    uint64_t value;
    __builtin_memcpy_inline(&value, p, sizeof value);
    return value;
}

static inline bool gpt_array(const uint8_t *h, uint64_t blocks, uint64_t *table_lba,
                             uint32_t *array_bytes) {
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
    *table_lba = table;
    *array_bytes = (uint32_t)bytes;
    return true;
}
