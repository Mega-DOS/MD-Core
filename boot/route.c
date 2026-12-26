// boot/route.c | Parse the complete bounded UEFI boot-device route.
//
// Firmware supplies untrusted node lengths and fields in the handoff. Check
// each node against the copied byte count before reading it; accept only the
// ACPI root, one PCI hop and a GPT partition. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "route.h"

static uint16_t read_le16(const uint8_t *p) {
    return (uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8);
}

static uint32_t read_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
        | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t read_le64(const uint8_t *p) {
    return (uint64_t)read_le32(p) | ((uint64_t)read_le32(p + 4) << 32);
}

static bool node(const uint8_t *p, size_t remaining, uint8_t type,
                 uint8_t subtype, uint16_t length) {
    return remaining >= 4 && p[0] == type && p[1] == subtype
        && read_le16(p + 2) == length && length <= remaining;
}

bool boot_route(const struct handoff *boot, struct boot_route *route) {
    if (!boot || !route || boot->device_bytes > sizeof boot->device) return false;
    const uint8_t *p = boot->device;
    size_t left = boot->device_bytes;
    struct boot_route found = {0};

    // The ACPI ID and UID identify a root. The board supplies the bus.
    if (!node(p, left, 2, 1, 12)) return false;
    found.hid = read_le32(p + 4);
    found.uid = read_le32(p + 8);
    p += 12; left -= 12;
    // PCI stores the three-bit function before the five-bit device.
    if (!node(p, left, 1, 1, 6) || p[4] > 7 || p[5] > 31) return false;
    found.function = p[4];
    found.device = p[5];
    p += 6; left -= 6;

    // The NVMe node carries NSID followed by the EUI-64.
    if (!node(p, left, 3, 23, 16)) return false;
    found.nsid = read_le32(p + 4);
    for (unsigned i = 0; i < sizeof found.eui; ++i) found.eui[i] = p[8 + i];
    p += 16; left -= 16;

    // The last two bytes select GPT and a GUID signature.
    if (!node(p, left, 4, 1, 42) || p[40] != 2 || p[41] != 2) return false;
    found.partition_number = read_le32(p + 4);
    found.first_lba = read_le64(p + 8);
    found.sectors = read_le64(p + 16);
    if (!found.sectors || found.first_lba > UINT64_MAX - (found.sectors - 1))
        return false;
    for (unsigned i = 0; i < sizeof found.partition_guid; ++i)
        found.partition_guid[i] = p[24 + i];
    p += 42; left -= 42;

    // End Entire consumes exactly the remaining four bytes.
    if (!node(p, left, 0x7f, 0xff, 4) || left != 4) return false;
    *route = found;
    return true;
}
