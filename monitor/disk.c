// monitor/disk.c  |  Check the device path and GPT evidence before publication.
//
// OVMF has exited. The driver has already stopped and the result belongs
// to the monitor. This is a read-only fixture check, with no authority
// to enable media writes. See ../driver/docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "disk.h"

static bool same(const void *left, const void *right, unsigned count) {
    const uint8_t *a = left, *b = right;
    for (unsigned i = 0; i < count; ++i)
        if (a[i] != b[i]) return false;
    return true;
}

static uint64_t disk_word(const uint8_t *p) {
    // The device path has unaligned fields. Q35 and GPT are both little endian.
    uint64_t value;
    __builtin_memcpy(&value, p, 8);
    return value;
}

bool boot_match(const struct handoff *boot, const struct nvme_report *r,
                const char *serial, uint64_t block, uint16_t requester) {
    // Reparse the whole firmware path at the point where disk evidence is
    // published, then bind it to the independently discovered PCI requester.
    struct boot_route route;
    if (!boot_route(boot, &route) || route.segment != 0 || route.bus != 0
        || requester != (uint16_t)(((uint16_t)route.bus << 8)
            | ((uint16_t)route.device << 3) | route.function)
        || route.nsid != r->nsid || r->nsid != 1
        || !same(route.eui, r->eui, sizeof route.eui)
        || !same(r->serial, serial, 6)
        || !same(r->serial + 6, "              ", 14)) return false;

    // Check geometry, the primary header and the first partition entry.
    // The disk GUID occupies 16 bytes at 56. The unique ESP GUID follows
    // its type GUID in the entry. Compare both against the loader's copy.
    // The two little-endian 32-bit fields at 80 and 84 share one
    // 64-bit load below. Require 128 entries of 128 bytes each.
    const uint8_t *header = r->header, *esp = r->entries;
    static const uint8_t efi_type[] = {
        0x28,0x73,0x2a,0xc1,0x1f,0xf8,0xd2,0x11,0xba,0x4b,0,0xa0,0xc9,0x3e,0xc9,0x3b
    };

    return r->mode == NVME_READ_BLOCK && r->lba == block && r->block_bytes == 512
        && block < r->blocks && r->blocks == 135168
        && same(header, "EFI PART", 8) && disk_word(header + 24) == 1
        && disk_word(header + 32) == r->blocks - 1 && same(header + 56, boot->disk_guid, 16)
        && disk_word(header + 72) == 2 && disk_word(header + 80) == 0x8000000080ULL
        && same(esp, efi_type, 16)
        && same(esp + 16, route.partition_guid, sizeof route.partition_guid)
        && route.first_lba == 2048 && route.sectors == 131072
        && disk_word(esp + 32) == route.first_lba
        && disk_word(esp + 40) == route.first_lba + route.sectors - 1;
}
