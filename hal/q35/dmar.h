// hal/q35/dmar.h  |  Resolve the attached NVMe function to a VT-d unit.
//
// The caller supplies retained ACPI bytes and the discovered bus 0,
// segment 0 functions and decoders. See ../docs/dma.md for the Q35 boundary.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "bar.h"

// The single root bus has 32 slots and eight functions per slot.
struct pci_functions { uint64_t bits[4]; };

static inline void pci_mark(struct pci_functions *set, uint8_t fn) {
    set->bits[fn / 64] |= 1ULL << (fn % 64);
}

static inline bool pci_present(const struct pci_functions *set, uint8_t fn) {
    return set->bits[fn / 64] & (1ULL << (fn % 64));
}

struct q35_bus {
    struct pci_functions present;
    struct bar_limits peers;
    struct span nvme;
};

// Only publish the requester's register page after checking every
// unit against the enumerated functions and measured PCI decoders.
bool q35_dmar(const uint8_t *table, size_t bytes, const struct q35_bus *bus,
              uint16_t requester, uint64_t *base);
