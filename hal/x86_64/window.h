// hal/x86_64/window.h  |  Own the temporary supervisor MMIO aperture.
//
// The caller holds this storage in supervisor identity-mapped RAM and
// reloads CR3 after each change. See ../docs/driver-dma.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stdint.h>

enum { WINDOW_PAGE = 4096, WINDOW_REGISTER_PAGES = 2 };

// All three pages fit under one PML4 entry. In the widest case the
// adjacent BAR pages straddle a 1 GiB boundary and the other register
// is in a third directory. Each page can then need its own leaf table.
struct device_window {
    alignas(WINDOW_PAGE) uint64_t tables[7][WINDOW_PAGE / sizeof(uint64_t)];
    uint64_t *slots[10];
    unsigned used, count;
};

// Start with zero-initialized storage and a supervisor identity root.
// An open window owns its added entries until close. A failed open
// leaves the root and any existing grant as they were at entry.
bool device_window_open(struct device_window *window, uint64_t *root,
                        unsigned bits, uintptr_t bar, uintptr_t remapper);
void device_window_close(struct device_window *window);
