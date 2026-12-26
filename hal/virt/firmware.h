// hal/virt/firmware.h  |  Select the flattened device tree from UEFI.
//
// Match the two little-endian halves of the configuration GUID used
// in the MD-Design UEFI experiment. See ../../boot/docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#define PLATFORM_GUID_LOW 0x41a5f19cb1b621d5ULL
#define PLATFORM_GUID_HIGH 0xe0aa692c15d90b83ULL
#define BOOT_MONITOR 0

// While firmware still owns the table, require the big-endian FDT magic.
// The pinned fixture supplies the actual device addresses. Do not follow
// this firmware pointer after ExitBootServices.
static inline bool platform_present(uint64_t address) {
    const uint8_t *fdt = (const uint8_t *)address;
    return fdt && fdt[0] == 0xd0 && fdt[1] == 0x0d && fdt[2] == 0xfe && fdt[3] == 0xed;
}
