// hal/dma.h  |  Private contract for the Q35 DMA bindings.
//
// Each buffer owns a whole page of the image. Their addresses are also
// physical addresses under both identity maps. See docs/dma.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "hal.h"

struct dma_pages {
    alignas(PAGE) volatile uint32_t submit[PAGE / 4];
    volatile uint32_t complete[PAGE / 4];
    volatile uint8_t answer[PAGE], guard[PAGE];
};
static_assert(sizeof(struct dma_pages) == 4 * PAGE);

void enable_probe_master(const struct machine *state);
uint16_t stop_nvme(const struct machine *state, bool mastering);
void vtd_start(struct dma_proof *proof, const struct dma_pages *pages);
bool vtd_clean(void);
bool vtd_denied(struct dma_fault *fault, uintptr_t address, uint8_t requester);
bool vtd_revoke(uintptr_t answer);
void vtd_retire(const struct dma_pages *pages, uint8_t requester);

// Single suspended caller on Q35. See docs/driver-dma.md. The HAL
// retains the pages through both CPU unmapping and controller reset.
void driver_dma_start(const struct machine *state, uintptr_t frames[5], bool io);
void driver_dma_stop(const struct machine *state);
void quiesce_devices(const struct machine *state);
void driver_grant(uintptr_t frames[5], bool io, uint8_t requester);
void driver_revoke(uint8_t requester);
