// driver/gpt.c  |  Decode a primary GPT after the device has stopped.
//
// The monitor supplies an untrusted report. Check the complete array
// before exposing a view of one partition. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "gpt.h"

static bool same(const void *left, const void *right, unsigned count) {
    const uint8_t *a = left, *b = right;
    for (unsigned i = 0; i < count; ++i)
        if (a[i] != b[i]) return false;
    return true;
}

static bool all_zero(const uint8_t *bytes, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i)
        if (bytes[i]) return false;
    return true;
}

static uint32_t crc32(const uint8_t *data, uint32_t bytes) {
    uint32_t crc = UINT32_MAX;
    for (uint32_t i = 0; i < bytes; ++i) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320 : 0);
    }
    return ~crc;
}

static bool gpt_checksums(const uint8_t *header, const uint8_t *entries, uint32_t bytes) {
    // GPT uses IEEE CRC-32 over the 92-byte header with its CRC field
    // cleared, then a separate CRC over the entire declared entry array.
    uint8_t copy[92];
    __builtin_memcpy_inline(copy, header, sizeof copy);
    __builtin_memset_inline(copy + 16, 0, sizeof(uint32_t));
    return crc32(copy, sizeof copy) == gpt_u32(header + 16)
        && crc32(entries, bytes) == gpt_u32(header + 88);
}

static bool valid_partitions(const struct nvme_report *r, uint32_t count, uint32_t stride) {
    const uint8_t *disk_guid = r->header + 56;
    uint64_t first = gpt_u64(r->header + 40), last = gpt_u64(r->header + 48);
    if (all_zero(disk_guid, 16)) return false;

    // The checked array holds at most 128 entries. Compare each occupied
    // record with the earlier records in place, keeping the stack small.
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t *entry = r->entries + i * stride;
        // GPT reserves any bytes by which the declared stride exceeds 128.
        if (!all_zero(entry + 128, stride - 128)) return false;
        if (all_zero(entry, 16)) continue;
        // UEFI GPT assigns attributes 0..2 and leaves 48..63 to
        // partition types. The intervening bits must be zero.
        if (gpt_u64(entry + 48) & 0x0000fffffffffff8ULL) return false;
        const uint8_t *guid = entry + 16;
        uint64_t start = gpt_u64(entry + 32), end = gpt_u64(entry + 40);
        if (all_zero(guid, 16) || same(guid, disk_guid, 16)
            || start > end || start < first || end > last) return false;

        for (uint32_t j = 0; j < i; ++j) {
            const uint8_t *other = r->entries + j * stride;
            if (all_zero(other, 16)) continue;
            if (same(guid, other + 16, 16)
                || (start <= gpt_u64(other + 40) && gpt_u64(other + 32) <= end)) return false;
        }
    }
    return true;
}

bool gpt_esp(const struct nvme_report *r, uint32_t number, struct gpt_partition *out) {
    const uint8_t *header = r->header;
    struct gpt_geometry table;
    if (!gpt_array(header, r->blocks, &table) || r->entries_bytes != table.bytes
        || !number || number > table.count || !all_zero(header + 92, sizeof r->header - 92)
        || !gpt_checksums(header, r->entries, table.bytes)
        || !valid_partitions(r, table.count, table.stride)) return false;

    // GPT entry numbers start at one. The checked array bounds the product.
    const uint8_t *esp = r->entries + (number - 1) * table.stride;
    static const uint8_t efi_type[] = {
        0x28,0x73,0x2a,0xc1,0x1f,0xf8,0xd2,0x11,0xba,0x4b,0,0xa0,0xc9,0x3e,0xc9,0x3b
    };
    if (!same(esp, efi_type, sizeof efi_type)) return false;
    uint64_t start = gpt_u64(esp + 32);
    *out = (struct gpt_partition){header + 56, esp + 16, start, gpt_u64(esp + 40) - start + 1};
    return true;
}
