// hal/q35/discovery.h  |  Reconcile board facts before the first allocation.
//
// Read retained ACPI bytes under the loader's identity map (bias zero).
// Host fixtures supply a low RAM backing instead. See ../docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "../hal.h"

// Return a STOP reason or publish the checked ledger and numeric ECAM span.
const char *q35_memory(const struct handoff *boot, uint64_t record, uint64_t installed,
                       uint64_t pciexbar, uintptr_t bias, struct machine *state);
