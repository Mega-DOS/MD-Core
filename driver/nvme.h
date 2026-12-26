// driver/nvme.h  |  One launch and its result on the disposable Q35 guest.
//
// The kernel provides fresh private pages outside the DMA grant. See
// docs/README.md for the address spaces and driver exit convention.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stdint.h>

// These are the three built-in requests the Process slot may launch.
// The report keeps a 32-bit field so the ring 3 image sees fixed bytes.
enum nvme_operation { NVME_IDENTIFY, NVME_FAULT_PROBE, NVME_READ_BLOCK };

// The first 72 bytes of Identify Controller. These are fixed-width,
// space-padded fields, not C strings.
struct nvme_identity {
    uint16_t vendor, subsystem;
    uint8_t serial[20], model[40], firmware[8];
};
static_assert(sizeof(struct nvme_identity) == 72);

// Only display trims trailing padding. Identity comparisons use every byte.
static inline unsigned nvme_serial_length(const struct nvme_identity *id) {
    unsigned count = sizeof id->serial;
    while (count && id->serial[count - 1] == ' ') --count;
    return count;
}

// The normal report fits one page. READ also returns a bounded GPT
// array for independent validation after the DMA grant has expired.
enum { GPT_MAX_BYTES = 16384, NVME_REPORT_PAGES = 5 };
struct nvme_report {
    uint64_t lba, blocks;
    uint32_t mode, block_bytes, nsid;
    uint32_t entries_bytes;
    struct nvme_identity controller;
    uint8_t eui[8], header[512], data[512], entries[GPT_MAX_BYTES];
};
