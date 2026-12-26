// hal/q35/route.h  |  Match the UEFI path to the enumerated endpoint.
//
// One host bridge and one validated MCFG segment. The loader supplies
// evidence, never a DMA grant. See ../../boot/docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "../../boot/route.h"

static inline bool q35_boot_route(const struct handoff *boot, uint16_t requester,
                                  struct boot_route *route) {
    // PNP0A03 instance zero names segment zero, bus zero on this board.
    // A requester with a nonzero bus byte cannot equal device << 3.
    // Slots 0 and 31 belong to the chipset. Keep the single-namespace,
    // first-partition fixture until independent geometry discovery.
    return boot_route(boot, route) && route->hid == 0x0a0341d0 && !route->uid
        && route->device && route->device < 31 && !route->function
        && requester == (route->device << 3) && route->nsid == 1
        && route->partition_number == 1;
}
