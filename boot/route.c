// boot/route.c | Parse the complete bounded UEFI boot-device route.
//
// Firmware supplies untrusted node lengths and fields in the handoff. Check
// each node against the copied byte count before reading it; accept only the
// measured Q35 root and one supported endpoint hop. See boot/route.h.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "route.h"

static uint16_t word(const uint8_t *p) {
    return (uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8);
}

static uint32_t dword(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
        | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t qword(const uint8_t *p) {
    return (uint64_t)dword(p) | ((uint64_t)dword(p + 4) << 32);
}

static bool node(const uint8_t *p, size_t remaining, uint8_t type,
                 uint8_t subtype, uint16_t length) {
    return remaining >= 4 && p[0] == type && p[1] == subtype
        && word(p + 2) == length && length <= remaining;
}

bool boot_route(const struct handoff *boot, struct boot_route *route) {
    if (!boot || !route || boot->device_bytes > sizeof boot->device) return false;
    const uint8_t *p = boot->device;
    size_t left = boot->device_bytes;
    struct boot_route found = {0};

    if (!node(p, left, 2, 1, 12) || dword(p + 4) != 0x0a0341d0
        || dword(p + 8) != 0) return false;
    p += 12; left -= 12;
    // The UEFI PCI node stores function before device. Only function
    // zero in an assignable slot on the Q35 root bus is supported.
    if (!node(p, left, 1, 1, 6) || p[4] || !p[5] || p[5] >= 31) return false;
    found.device = p[5];
    p += 6; left -= 6;

    if (!node(p, left, 3, 23, 16)) return false;
    found.nsid = dword(p + 4);
    if (found.nsid != 1) return false;
    for (unsigned i = 0; i < sizeof found.eui; ++i) found.eui[i] = p[8 + i];
    p += 16; left -= 16;

    if (!node(p, left, 4, 1, 42) || dword(p + 4) != 1
        || p[40] != 2 || p[41] != 2) return false;
    found.partition_number = dword(p + 4);
    found.first_lba = qword(p + 8);
    found.sectors = qword(p + 16);
    if (!found.sectors || found.first_lba > UINT64_MAX - (found.sectors - 1))
        return false;
    for (unsigned i = 0; i < sizeof found.partition_guid; ++i)
        found.partition_guid[i] = p[24 + i];
    p += 42; left -= 42;

    if (!node(p, left, 0x7f, 0xff, 4) || left != 4) return false;
    *route = found;
    return true;
}
