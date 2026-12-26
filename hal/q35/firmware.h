// hal/q35/firmware.h  |  Select the ACPI 2.0 root from UEFI.
//
// Match the two little-endian halves of the configuration GUID used
// in the MD-Design UEFI experiment. See ../../boot/docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#define PLATFORM_GUID_LOW 0x11d3e4f18868e871ULL
#define PLATFORM_GUID_HIGH 0x81883cc7800022bcULL
#define BOOT_MONITOR 1

// The loader records the root. The board checks it against the final map.
static inline bool platform_present(uint64_t address) { return address != 0; }
