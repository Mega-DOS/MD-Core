// hal/q35/acpi.h  |  Read ACPI fields from bounded, retained bytes.
//
// Callers first check the range. ACPI can be unaligned and both the
// fixture and the guest are little-endian. See ../docs/dma.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stdbool.h>
#include <stdint.h>

static inline uint16_t read_le16(const uint8_t *p) {
    uint16_t value;
    __builtin_memcpy_inline(&value, p, sizeof value);
    return value;
}

static inline uint32_t read_le32(const uint8_t *p) {
    uint32_t value;
    __builtin_memcpy_inline(&value, p, sizeof value);
    return value;
}

static inline uint64_t read_le64(const uint8_t *p) {
    uint64_t value;
    __builtin_memcpy_inline(&value, p, sizeof value);
    return value;
}

static inline bool checksum(const uint8_t *p, unsigned length) {
    uint8_t sum = 0;
    for (unsigned i = 0; i < length; ++i) sum += p[i];
    return !sum;
}
