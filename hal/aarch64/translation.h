// hal/aarch64/translation.h  |  Check the result of a native AT instruction.
//
// Cortex-A53 uses the 64-bit PAR_EL1 format. The caller passes a
// page-aligned device address. See ../../boot/docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stdbool.h>
#include <stdint.h>

static inline bool arm_device_page(uint64_t address, uint64_t result) {
    // F at bit zero distinguishes a fault from a translated address.
    // For this CPU the output frame is in bits 47:12. Compare it to
    // the entire input so neither a shifted alias nor high bits pass.
    // ATTR in 63:56 must encode Device memory (0000 dd 00).
    return !(result & 1) && (result & 0x0000fffffffff000ULL) == address
        && !((result >> 56) & 0xf3);
}
