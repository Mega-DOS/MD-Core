// hal/tests/test_virt.c  |  Prove the ArmVirt loader bounds and UART gate.
//
// Stand in for the tree decoder to count accesses across stale keys.
// No physical address in a synthetic descriptor is dereferenced here.
// See ../../boot/docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include <assert.h>
#include <string.h>
#include "../virt/firmware.h"
#include "../virt/pl011.h"
#include "../aarch64/translation.h"

static unsigned calls;
static struct handoff boot;
static const struct virt_resources facts = {
    .memory.banks = {{0x50000000, RAM_BYTES}}, .uart = {0x12340000, PAGE}
};

bool virt_tree(const uint8_t *tree, size_t available, struct virt_resources *out) {
    ++calls;
    assert((uintptr_t)tree == 0x50000008 && available == 2 * PAGE - 8);
    *out = facts;
    return true;
}

static void describe(unsigned i, uint32_t type, uint64_t base, uint64_t pages) {
    struct region r = {.type = type, .base = base, .pages = pages};
    memcpy(boot.map + i * boot.stride, &r, sizeof r);
}

int main(void) {
    boot = (struct handoff){.platform_table = 0x50000008, .stride = sizeof(struct region),
                            .map_bytes = 2 * sizeof(struct region), .map_version = 1};
    describe(1, 7, 0x51000000, 4);
    describe(0, 7, 0x50000000, 2);
    assert(!platform_prepare(&boot, false) && !calls); // Free pages do not hold a tree.
    describe(0, 4, 0x50000000, UINT64_MAX);
    assert(!platform_prepare(&boot, false) && !calls);
    describe(0, 4, 0x50000000, 2);
    describe(1, 11, 0x50001000, 1);
    assert(!platform_prepare(&boot, false) && !calls); // Partial overlap with MMIO.
    describe(1, 7, 0x51000000, 4);
    assert(platform_prepare(&boot, false) && calls == 1 && !boot.platform_table);
    assert(virt_board()->uart.base == facts.uart.base);
    // A stale exit key permits another map, never another tree traversal.
    describe(0, 7, 0x50000000, 2);
    assert(platform_prepare(&boot, true) && calls == 1);
    describe(1, 0, facts.uart.base, 1);
    assert(!platform_prepare(&boot, true) && calls == 1);
    assert(!virt_board());
    boot.platform_table = 0x50000008;
    describe(0, 4, 0x50000000, 2);
    describe(1, 7, facts.uart.base, 1);
    assert(!platform_prepare(&boot, false) && calls == 2 && !virt_board());
    // PAR_EL1 must prove a successful identity translation with Device
    // attributes. A normal cacheable alias is unsafe for a polled UART.
    uint64_t address = facts.uart.base;
    assert(arm_device_page(address, address | 0x900));
    assert(!arm_device_page(address, 1)); // Translation fault.
    assert(!arm_device_page(address, address + PAGE));
    assert(!arm_device_page(address, address | (0xffULL << 56)));
    assert(!arm_device_page(1ULL << 52, 0));
    assert(!arm_device_page(address, address | (1ULL << 56))); // Non-Device ATTR.
    uint32_t uart[7] = {[6] = 32};
    assert(!pl011_put(uart, 'A') && !uart[0]);
    uart[6] = 0;
    assert(pl011_put(uart, 'B') && uart[0] == 'B');
}
