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
    // MQES counts from zero. CSS bit 37 must allow NVM reads. The driver
    // uses 4 KiB pages (MPSMIN zero) and adjacent doorbells (DSTRD zero).
    // Four doorbells cover submission and completion for queues 0 and 1.
    // PMRS and CMBS would put controls for additional memory windows
    // in the page the driver can write. Neither mode is supported.
    if (cap & (3ULL << 56)) return false;
    unsigned stride = 4u << ((cap >> 32) & 15);
    return depth >= 2 && (uint16_t)cap >= depth - 1 && (cap & (1ULL << 37))
        && !((cap >> 48) & 15) && DOORBELLS + 3 * stride + 4 <= 8192 && stride == 4;
}

static inline uint32_t nvme_admin_size(unsigned depth) {
    // Equal capacities, both encoded as the last valid index.
    return ((depth - 1) << 16) | (depth - 1);
}
