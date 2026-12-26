// hal/q35/vtd_layout.h  |  Numeric binding of one Q35 VT-d unit.
//
// The board checks the MMIO page before reading capabilities. Offsets
// are in bytes from that page. See ../docs/dma.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stdbool.h>
#include <stdint.h>

struct vtd_unit {
    uint64_t base;
    uint16_t iotlb, fault;
};

bool q35_vtd_layout(uint64_t cap, uint64_t ext, struct vtd_unit *unit);
