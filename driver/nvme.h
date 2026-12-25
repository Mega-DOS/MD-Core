// driver/nvme.h  |  One launch and its result on the disposable Q35 guest.
//
// The kernel provides a fresh private page outside the DMA grant. See
// docs/README.md for the address spaces and driver exit convention.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stdint.h>

struct nvme_report {
    uint64_t lba, blocks;
    uint32_t mode, block_bytes, nsid;
    uint8_t serial[20], eui[8], header[512], entries[512], data[512];
};
