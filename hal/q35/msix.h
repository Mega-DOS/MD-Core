// hal/q35/msix.h  |  Decode the Q35 NVMe function's MSI-X layout.
//
// The caller supplies PCI dwords and the assigned BAR0 size. The decoder
// uses offsets only. See ../docs/driver-dma.md for the driver grant.
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stdbool.h>
#include <stdint.h>

struct msix_layout {
    uint32_t table, pba;
    uint16_t vectors;
    uint8_t capability;
};

// Check that interrupts are disabled and that both MSI-X ranges fit inside
// BAR0 beyond the driver grant. Publish the layout only on success.
bool q35_msix(const uint32_t config[64], uint64_t bar_bytes, struct msix_layout *result);
