// microkernel/memory.h  |  Charge physical backing once across RAM banks.
//
// The board declares sorted, page-aligned byte ranges. Empty trailing
// slots have zero length. See docs/README.md and ../boot/docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "../boot/stage0.h"

struct span { uint64_t base, bytes; };
struct memory_profile {
    struct span banks[4];    // Installed RAM, including reserved holes.
    struct span holes[4];    // Missing from the firmware map, still charged.
    struct span devices[8];  // Permitted non-RAM apertures.
    struct span reserved[8]; // Board reservations, even if firmware describes them.
};
struct ledger { uint64_t total, free, image, retained; }; // Counts in pages.

// This single-image fixture retains the handoff inside its loader image.
// A failed check must leave the caller's ledger unchanged.
bool memory_account(const struct handoff *boot, uint64_t record_address,
                    const struct memory_profile *profile, struct ledger *result);
