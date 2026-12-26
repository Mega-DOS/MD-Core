// hal/dma.h  |  Private contract for the Q35 DMA bindings.
//
// Each buffer owns a whole page of the image. Their addresses are also
// physical addresses under both identity maps. See docs/dma.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "hal.h"

// On bus zero the requester ID for 00:01.0 is (slot << 3) | function.
enum { NVME = 1 << 3 };
struct dma_pages {
    alignas(PAGE) volatile uint32_t submit[PAGE / 4];
    volatile uint32_t complete[PAGE / 4];
    volatile uint8_t answer[PAGE], guard[PAGE];
};
static_assert(sizeof(struct dma_pages) == 4 * PAGE);

// MFENCE orders CPU stores before a device sees a new table or command.
// The memory clobber keeps the compiler on the same side of that fence.
static inline void dma_fence(void) {
    __asm__ volatile("mfence" ::: "memory");
}

void enable_probe_master(void);
uint16_t stop_nvme(uintptr_t base);
void vtd_start(struct dma_proof *proof, const struct dma_pages *pages);
bool vtd_clean(void);
bool vtd_denied(struct dma_fault *fault, uintptr_t address);
bool vtd_revoke(uintptr_t answer);
void vtd_retire(const struct dma_pages *pages);

// Single suspended caller on Q35. See docs/driver-dma.md. The HAL
// retains the pages through both CPU unmapping and controller reset.
void driver_dma_start(const struct machine *state, uintptr_t frames[5], bool io);
void driver_dma_stop(const struct machine *state);
void quiesce_devices(const struct machine *state);
void driver_grant(uintptr_t frames[5], bool io);
void driver_revoke(void);
