// driver/namespace.h  |  Choose the supported NVM namespace format.
//
// Decode the controller's 4 KiB Identify Namespace answer as little-endian
// bytes after observing its completion. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stdint.h>

static inline uint64_t nvme_namespace_u64(const volatile uint8_t *field) {
    uint64_t value = 0;
    for (unsigned i = 8; i; --i) value = (value << 8) | field[i - 1];
    return value;
}

static inline uint64_t nvme_namespace_blocks(const volatile uint8_t *identify) {
    // FLBAS selects one of the first 16 legacy descriptors starting at 128.
    // The high bits select extended indices or interleaved metadata.
    unsigned format = identify[26], last = identify[25];
    if (format > 15 || last > 63 || format > last || identify[29]) return 0;
    const volatile uint8_t *descriptor = identify + 128 + 4 * format;
    // Each block must contain only 2^9 data bytes. Relative Performance
    // uses only the two low bits of the descriptor's final byte.
    if (descriptor[0] || descriptor[1] || descriptor[2] != 9 || descriptor[3] > 3) return 0;

    // NSZE is the addressable range. NCAP can be smaller only with thin
    // provisioning, and NUSE counts the allocated blocks within NCAP.
    uint64_t size = nvme_namespace_u64(identify);
    uint64_t capacity = nvme_namespace_u64(identify + 8);
    uint64_t used = nvme_namespace_u64(identify + 16);
    if (!capacity || capacity > size || used > capacity
        || (!(identify[24] & 1) && capacity != size)) return 0;
    return size;
}
