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

#include "tree.h"

// No early port exists on Arm. The first safe UART decision requires
// the firmware map and tree, both checked by platform_prepare.
static inline bool console_absent(void) { return false; }

// ArmVirt supplies transient firmware storage. Copy only scalar facts
// on the first map, then recheck ownership on every exit attempt.
bool platform_prepare(struct handoff *boot, bool retry);
const struct virt_resources *virt_board(void);
