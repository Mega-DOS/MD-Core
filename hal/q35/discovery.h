// hal/q35/discovery.h  |  Reconcile board facts before the first allocation.
//
// Read retained ACPI bytes under the loader's identity map (bias zero).
// Host fixtures supply a low RAM backing instead. See ../docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "../hal.h"

// Return a STOP reason or publish the checked ledger and numeric ECAM and DMAR spans.
const char *q35_memory(const struct handoff *boot, uint64_t record, uint64_t installed,
                       uint64_t pciexbar, uintptr_t bias, struct machine *state);

// A checked configuration window is never a usable device BAR. Test
// the whole BAR before the first register access or framebuffer map.
static inline bool outside_ecam(struct span ecam, uint64_t base, uint64_t bytes) {
    if (!ecam.bytes || !bytes || bytes > UINT64_MAX - base) return false;
    return base < ecam.base ? bytes <= ecam.base - base : base - ecam.base >= ecam.bytes;
}
