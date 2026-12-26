// hal/x86_64/window.c  |  Install and retire a narrow x86-64 MMIO window.
//
// Only the caller switches or flushes the active CPU translation root.
// See ../docs/driver-dma.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "window.h"
#include "capabilities.h"

enum { PRESENT = 1, WRITE = 2, DEVICE = 24, ACCESSED = 32, INDEX = 511 };
static const uint64_t ADDRESS = 0x000ffffffffff000ULL, NX = 1ULL << 63;

static bool link_slot(struct device_window *window, uint64_t *slot, uint64_t entry) {
    if (*slot || window->count == sizeof window->slots / sizeof *window->slots)
        return false;
    window->slots[window->count++] = slot;
    *slot = entry;
    return true;
}

static bool map_identity(struct device_window *window, uint64_t *table, uintptr_t address) {
    for (int shift = 39; shift >= 21; shift -= 9) {
        uint64_t *slot = table + ((address >> shift) & INDEX);
        if (!*slot) {
            if (window->used == sizeof window->tables / sizeof *window->tables)
                return false;
            uintptr_t child = (uintptr_t)window->tables[window->used++];
            if (!link_slot(window, slot, child | PRESENT | WRITE)) return false;
        } else if (!(*slot & ADDRESS) ||
                   (*slot & ~(ADDRESS | ACCESSED)) != (PRESENT | WRITE)) {
            // The HAL creates writable supervisor links. The CPU can
            // add Accessed. Anything else might be a large leaf, an
            // inactive slot or a parent with different permissions.
            return false;
        }
        table = (uint64_t *)(*slot & ADDRESS);
    }
    uint64_t *leaf = table + ((address >> 12) & INDEX);
    return link_slot(window, leaf, address | NX | DEVICE | WRITE | PRESENT);
}

static bool register_span(unsigned bits, uintptr_t base, unsigned bytes) {
    // The Process root shares the supervisor branches of PML4 slot 0
    // except for the private 1..2 GiB window.
    return base && !(base & (WINDOW_PAGE - 1)) && cpu_span(bits, base, bytes)
        && base <= (1ULL << 39) - bytes
        && (base >= 0x80000000 || base + bytes <= 0x40000000);
}

bool device_window_open(struct device_window *window, uint64_t *root,
                        unsigned bits, uintptr_t bar, uintptr_t remapper) {
    if (window->count || !register_span(bits, bar, WINDOW_REGISTER_PAGES * WINDOW_PAGE)
        || !register_span(bits, remapper, WINDOW_PAGE)) return false;
    if (map_identity(window, root, bar) &&
        map_identity(window, root, bar + WINDOW_PAGE) &&
        map_identity(window, root, remapper)) return true;
    device_window_close(window);
    return false;
}

void device_window_close(struct device_window *window) {
    // Unlink children before their parents. Existing parents were never
    // journaled and remain in place, along with any sibling mappings.
    while (window->count) *window->slots[--window->count] = 0;
    window->used = 0;
}
