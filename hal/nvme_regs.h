// hal/nvme_regs.h  |  Common NVMe register layout on the Q35 fixture.
//
// The startup probe and the separately linked driver use different
// mappings for these same BAR offsets. See docs/driver-dma.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stdint.h>

enum {
    CAP = 0, INTMS = 0x0c, CC = 0x14, CSTS = 0x1c,
    AQA = 0x24, ASQ = 0x28, ACQ = 0x30, DOORBELLS = 0x1000,
    // CC.EN starts the controller. The log2 size fields request
    // 64-byte submission entries and 16-byte completion entries.
    ENABLE = (4 << 20) | (6 << 16) | 1
};

static inline bool nvme_queue_supported(uint64_t cap, unsigned depth) {
    // MQES counts from zero. DSTRD (35:32) and MPSMIN (51:48)
    // must both be zero for 32-bit doorbells and 4 KiB pages.
    return (uint16_t)cap >= depth - 1 && !((cap >> 32) & 15) && !((cap >> 48) & 15);
}

static inline uint32_t nvme_admin_size(unsigned depth) {
    // Equal capacities, both encoded as the last valid index.
    return ((depth - 1) << 16) | (depth - 1);
}
