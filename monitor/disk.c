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
                const char *serial, uint64_t block) {
    // Only the measured ACPI root / PCI 00:01.0 / NVMe / HD / end path.
    // The NVMe node carries the namespace ID followed by eight EUI bytes.
    // An all-zero EUI on this fixture gives no independent identity.
    static const uint8_t route[] = {
        2,1,12,0,0xd0,0x41,3,0x0a,0,0,0,0, 1,1,6,0,0,1, 3,23,16,0
    };
    const uint8_t *path = boot->device, *hd = path + 34;
    if (boot->device_bytes != 80 || !same(path, route, sizeof route)
        || !same(path + 22, &r->nsid, 4) || r->nsid != 1 || !same(path + 26, r->eui, 8)
        || !same(r->serial, serial, 6) || !same(r->serial + 6, "              ", 14)
        || !same(hd, "\x04\x01\x2a\0\x01\0\0\0", 8)
        || !same(hd + 40, "\x02\x02\x7f\xff\x04\0", 6)) return false;

    // Check geometry, the primary header and the first partition entry.
    // The disk GUID occupies 16 bytes at 56. The unique ESP GUID follows
    // its type GUID in the entry. Compare both against the loader's copy.
    // The two little-endian 32-bit fields at 80 and 84 share one
    // 64-bit load below. Require 128 entries of 128 bytes each.
    const uint8_t *header = r->header, *esp = r->entries;
    static const uint8_t efi_type[] = {
        0x28,0x73,0x2a,0xc1,0x1f,0xf8,0xd2,0x11,0xba,0x4b,0,0xa0,0xc9,0x3e,0xc9,0x3b
    };
    uint64_t first = disk_word(hd + 8), length = disk_word(hd + 16);
    return r->mode == NVME_READ_BLOCK && r->lba == block && r->block_bytes == 512
        && block < r->blocks && r->blocks == 135168
        && same(header, "EFI PART", 8) && disk_word(header + 24) == 1
        && disk_word(header + 32) == r->blocks - 1 && same(header + 56, boot->disk_guid, 16)
        && disk_word(header + 72) == 2 && disk_word(header + 80) == 0x8000000080ULL
        && same(esp, efi_type, 16) && same(esp + 16, hd + 24, 16)
        && first == 2048 && length == 131072
        && disk_word(esp + 32) == first && disk_word(esp + 40) == first + length - 1;
}
