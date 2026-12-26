// hal/tests/test_window.c  |  Walk the actual supervisor MMIO page tables.
//
// Host pointers stand in for identity-mapped table addresses. Device
// frame numbers are never dereferenced. See ../docs/driver-dma.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include <assert.h>
#include <stdio.h>
#include "../x86_64/window.h"

enum { PRESENT = 1, WRITE = 2, USER = 4, DEVICE = 24 };
static const uint64_t ADDRESS = 0x000ffffffffff000ULL, NX = 1ULL << 63;
static const uintptr_t BAR = 0x942160000, VTD = 0xfed90000;
alignas(4096) static uint64_t root[512];
alignas(4096) static uint64_t low[512], io[512], registers[512];
static struct device_window window;

static uint64_t translate(uintptr_t address) {
    const uint64_t *table = root;
    for (int shift = 39; shift > 12; shift -= 9) {
        uint64_t link = table[(address >> shift) & 511];
        if (!(link & PRESENT)) return 0;
        assert((link & (WRITE | USER | 0x80)) == WRITE);
        table = (const uint64_t *)(link & ADDRESS);
    }
    return table[(address >> 12) & 511];
}

static void alternate_bar_uses_its_actual_page_indices(void) {
    // Both pages must fit even when PML4 slot zero could address more.
    assert(!device_window_open(&window, root, 35, BAR, VTD));
    assert(!device_window_open(&window, root, 36, (1ULL << 36) - 4096, VTD));
    assert(!device_window_open(&window, root, 36, BAR, 1ULL << 36));
    assert(!root[0] && !window.count);
    assert(device_window_open(&window, root, 36, BAR, VTD));
    uint64_t rights = PRESENT | WRITE | DEVICE | NX;
    assert(translate(0x942160000) == (0x942160000 | rights));
    assert(translate(0x942161000) == (0x942161000 | rights));
    assert(!translate(0x94215f000));
    assert(!translate(0x942162000));
    assert(!translate(0x942163000));
    device_window_close(&window);
}

static void remapper_and_bar_are_retired_together(void) {
    assert(device_window_open(&window, root, 48, BAR, VTD));
    assert(translate(0xfed90000) == (0xfed90000 | PRESENT | WRITE | DEVICE | NX));
    assert(!translate(0xfed91000));
    device_window_close(&window);
    assert(device_window_open(&window, root, 48, BAR, 0xd1234000));
    assert(translate(0xd1234000) == (0xd1234000 | PRESENT | WRITE | DEVICE | NX));
    assert(!translate(VTD));
    device_window_close(&window);
    assert(!translate(BAR));
    assert(!translate(0xd1234000));
    assert(!translate(VTD));
    assert(device_window_open(&window, root, 48, BAR, VTD));
    device_window_close(&window);
}

static void a_conflict_rolls_back_only_the_new_paths(void) {
    // The second BAR page crosses into the same directory as the
    // remapper, where it encounters a preexisting translation.
    root[0] = (uintptr_t)low | PRESENT | WRITE;
    low[3] = (uintptr_t)io | PRESENT | WRITE | 0x20;
    io[0] = (uintptr_t)registers | PRESENT | WRITE;
    registers[0] = 0xc0000000 | PRESENT | WRITE | NX;
    registers[1] = 0xc0001000 | PRESENT | WRITE | NX;
    uint64_t neighbor = translate(0xc0000000);
    assert(!device_window_open(&window, root, 48, 0xbffff000, VTD));
    assert(!translate(0xbffff000));
    assert(!translate(VTD));
    assert(!low[2]);
    assert(low[3] == ((uintptr_t)io | PRESENT | WRITE | 0x20));
    assert(translate(0xc0000000) == neighbor);

    // A cleared conflict can be retried with the same pool and root.
    registers[0] = 0;
    assert(device_window_open(&window, root, 48, 0xbffff000, VTD));
    assert(translate(0xbffff000) == (0xbffff000 | PRESENT | WRITE | DEVICE | NX));
    assert(translate(0xc0000000) == (0xc0000000 | PRESENT | WRITE | DEVICE | NX));
    device_window_close(&window);
    assert(io[0] == ((uintptr_t)registers | PRESENT | WRITE));
    assert(!translate(0xc0000000));
    assert(translate(0xc0001000) == (0xc0001000 | PRESENT | WRITE | NX));
    root[0] = 0;
}

static void never_walk_an_incompatible_parent(void) {
    root[0] = (uintptr_t)low | PRESENT | WRITE;
    const uint64_t incompatible[] = {PRESENT, PRESENT | WRITE | USER,
                                     PRESENT | WRITE | 0x80, WRITE};
    for (unsigned i = 0; i < sizeof incompatible / sizeof *incompatible; ++i) {
        low[3] = (uintptr_t)io | incompatible[i];
        assert(!device_window_open(&window, root, 48, 0xbffff000, VTD));
        assert(!low[2]);
        assert(low[3] == ((uintptr_t)io | incompatible[i]));
    }
    root[0] = 0;
}

static void reject_unrepresentable_or_reserved_addresses(void) {
    const uintptr_t invalid[] = {
        BAR + 1, 0x3ffff000, 0x40000000, (1ULL << 39) - 4096,
        1ULL << 39, UINTPTR_MAX - 4095
    };
    for (unsigned i = 0; i < sizeof invalid / sizeof *invalid; ++i) {
        assert(!device_window_open(&window, root, 48, invalid[i], VTD));
        assert(!translate(VTD));
    }
    assert(!device_window_open(&window, root, 48, BAR, 0x40000000));
    assert(!device_window_open(&window, root, 48, BAR, BAR + 4096));
    assert(!translate(BAR));
}

static void an_active_grant_keeps_its_mappings(void) {
    assert(device_window_open(&window, root, 48, BAR, VTD));
    assert(!device_window_open(&window, root, 48, BAR, VTD));
    assert(translate(BAR) == (BAR | PRESENT | WRITE | DEVICE | NX));
    assert(translate(VTD) == (VTD | PRESENT | WRITE | DEVICE | NX));
    device_window_close(&window);
}

int main(void) {
    alternate_bar_uses_its_actual_page_indices();
    remapper_and_bar_are_retired_together();
    a_conflict_rolls_back_only_the_new_paths();
    never_walk_an_incompatible_parent();
    reject_unrepresentable_or_reserved_addresses();
    an_active_grant_keeps_its_mappings();
    puts("MMIO window tests passed");
}
