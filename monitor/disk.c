// monitor/disk.c  |  Check the device path and GPT evidence before publication.
//
// OVMF has exited. The driver has already stopped and the result belongs
// to the monitor. The firmware evidence and native reads bind the result
// to the selected boot partition. See ../driver/docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "disk.h"
#include "../driver/gpt.h"
#include "../hal/q35/route.h"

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

static bool match_identity(const struct handoff *boot, const struct nvme_report *r,
                           const struct nvme_identity *controller, uint16_t requester,
                           struct boot_route *route) {
    // Bind the firmware path to the independently enumerated PCI requester.
    // The EUI can be zero, so also require the full Controller and Namespace
    // evidence and the whole-disk geometry recorded by the loader.
    return r && controller && q35_boot_route(boot, requester, route)
        && route->nsid == r->nsid && same(route->eui, r->eui, sizeof route->eui)
        && same(&r->controller, controller, sizeof r->controller)
        && r->block_bytes == 512 && r->blocks && r->blocks == boot->disk_blocks;
}

bool identity_match(const struct handoff *boot, const struct nvme_report *r,
                    const struct nvme_identity *controller, uint16_t requester) {
    struct boot_route route;
    return match_identity(boot, r, controller, requester, &route);
}

bool boot_match(const struct handoff *boot, const struct nvme_report *r,
                const struct nvme_identity *controller, uint64_t block, uint16_t requester) {
    struct boot_route route;
    if (!match_identity(boot, r, controller, requester, &route)
        || r->mode != NVME_READ_BLOCK || r->lba != block || block >= r->blocks) return false;

    const uint8_t *header = r->header;
    uint64_t table_lba;
    uint32_t array_bytes;
    // The reserved part of the primary header sector follows the bytes
    // copied by firmware and is outside the header's checksummed extent.
    if (!gpt_array(header, r->blocks, &table_lba, &array_bytes)
        || r->entries_bytes != array_bytes
        || !same(header, boot->disk_header, sizeof boot->disk_header)
        || !all_zero(header + sizeof boot->disk_header, sizeof r->header - sizeof boot->disk_header)
        || !same(header + 56, boot->disk_guid, sizeof boot->disk_guid)
        || !gpt_checksums(header, r->entries, array_bytes)) return false;

    // The Hard Drive device path uses a one-based GPT entry number. Bound
    // it before multiplying by the stride of this independently read array.
    uint32_t count = gpt_u32(header + 80), stride = gpt_u32(header + 84);
    if (route.partition_number > count || !valid_partitions(r, count, stride)) return false;
    const uint8_t *esp = r->entries + (route.partition_number - 1) * stride;
    static const uint8_t efi_type[] = {
        0x28,0x73,0x2a,0xc1,0x1f,0xf8,0xd2,0x11,0xba,0x4b,0,0xa0,0xc9,0x3e,0xc9,0x3b
    };
    return same(esp, efi_type, sizeof efi_type)
        && same(esp + 16, route.partition_guid, sizeof route.partition_guid)
        && gpt_u64(esp + 32) == route.first_lba
        && gpt_u64(esp + 40) == route.first_lba + (route.sectors - 1);
}
