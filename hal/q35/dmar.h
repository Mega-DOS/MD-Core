// hal/q35/dmar.h  |  Resolve the attached NVMe function to a VT-d unit.
//
// The caller supplies retained ACPI bytes and the discovered bus 0,
// segment 0 function bitmap. See ../docs/dma.md for the Q35 boundary.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The requester is a PCI bus:slot.function ID. For low byte n, bit
// n%64 of present[n/64] records discovery on bus zero. Only success
// writes base, a physical register address for the caller to check as MMIO.
bool q35_dmar(const uint8_t *table, size_t bytes, const uint64_t present[4],
              uint16_t requester, uint64_t *base);
