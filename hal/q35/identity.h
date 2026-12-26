// hal/q35/identity.h  |  Match Identify Controller to the live PCI function.
//
// A successful completion alone cannot prove a DMA write. The caller
// first poisons the answer page. See ../docs/dma.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "../../driver/nvme.h"
#include <stdbool.h>

static inline bool identity_field(const uint8_t *bytes, unsigned count) {
    bool present = false;
    for (unsigned i = 0; i < count; ++i) {
        if (bytes[i] < 32 || bytes[i] > 126) return false;
        if (bytes[i] != ' ') present = true;
    }
    return present;
}

static inline const char *controller_reply(const volatile uint8_t *answer, uint16_t pci_vendor,
                                    struct nvme_identity *out) {
    // Only the first 72 bytes describe the fixed-width identity. Take
    // one snapshot after completion before validating its contents.
    struct nvme_identity id;
    uint8_t *bytes = (uint8_t *)&id;
    for (unsigned i = 0; i < sizeof id; ++i) bytes[i] = answer[i];
    if (!identity_field(id.serial, sizeof id.serial)
        || !identity_field(id.model, sizeof id.model)
        || !identity_field(id.firmware, sizeof id.firmware)) return "DMA allowed write";
    if (id.vendor != pci_vendor) return "NVMe controller identity";
    __builtin_memcpy_inline(out, &id, sizeof id);
    return 0;
}
