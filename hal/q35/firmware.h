// hal/q35/firmware.h  |  Select the ACPI 2.0 root from UEFI.
//
// Match the two little-endian halves of the configuration GUID used
// in the MD-Design UEFI experiment. See ../../boot/docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "resources.h"

// Firmware still owns the UART. A single read of LSR (COM1 + 5)
// can reveal a floating bus without resetting a FIFO or changing DLAB.
// The full probe and authorization still belong to native takeover.
static inline bool console_absent(void) {
    return in8(COM1_PORT + 5) == UINT8_MAX;
}

#define PLATFORM_GUID_LOW 0x11d3e4f18868e871ULL
#define PLATFORM_GUID_HIGH 0x81883cc7800022bcULL
#define BOOT_MONITOR 1

// The loader preserves the ACPI root for checked access after exit.
static inline bool platform_prepare(struct handoff *boot, bool retry) {
    (void)retry;
    return boot->platform_table != 0;
}
