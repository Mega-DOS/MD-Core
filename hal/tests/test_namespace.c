// hal/tests/test_namespace.c  |  Check NVMe namespace format evidence.
//
// Fixed Identify Namespace bytes exercise the decoder without PCI or DMA.
// See ../../driver/docs/README.md for the independent read.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include <assert.h>
#include <stdio.h>
#include "../../driver/namespace.h"

static void selects_the_active_format(void) {
    uint8_t identify[4096] = {
        [0] = 0x60, [4] = 1,  // NSZE = 0x100000060
        [8] = 0x60, [12] = 1, // NCAP = NSZE with thin provisioning off
        [16] = 0x20,          // NUSE = 32
        [25] = 3, [26] = 3,   // Four formats. FLBAS selects index 3.
        [130] = 12,           // Index 0 describes 4096-byte blocks.
        [142] = 9, [143] = 2  // Index 3 describes 512-byte blocks.
    };
    assert(nvme_namespace_blocks(identify) == 0x100000060ULL);
}

static void rejects_unsupported_formats(void) {
    uint8_t identify[4096] = {[0] = 64, [8] = 64, [16] = 64, [130] = 9};
    static const struct { unsigned at; uint8_t value; } unsupported[] = {
        {25, 64},   // NLBAF exceeds the 64 possible formats.
        {26, 1},    // LBA format beyond NLBAF.
        {26, 0x10}, // FLBAS interleaved metadata.
        {26, 0x20}, // FLBAS extended format index.
        {26, 0x80}, // Reserved FLBAS bit.
        {29, 1},    // Protection information enabled.
        {129, 1},   // Nonzero metadata size, high byte.
        {130, 12},  // 4096-byte logical blocks.
        {131, 4}    // Reserved descriptor bit above Relative Performance.
    };
    assert(nvme_namespace_blocks(identify) == 64);
    for (unsigned i = 0; i < sizeof unsupported / sizeof *unsupported; ++i) {
        unsigned at = unsupported[i].at;
        uint8_t previous = identify[at];
        identify[at] = unsupported[i].value;
        assert(!nvme_namespace_blocks(identify));
        identify[at] = previous;
    }
}

static void reconciles_size_capacity_and_utilization(void) {
    uint8_t identify[4096] = {[0] = 64, [8] = 32, [24] = 1, [130] = 9};
    assert(nvme_namespace_blocks(identify) == 64); // Valid thin namespace, no allocated blocks.
    identify[24] = 0;
    assert(!nvme_namespace_blocks(identify));      // Thick namespace must expose NCAP = NSZE.
    identify[24] = 1;
    identify[8] = 65;
    assert(!nvme_namespace_blocks(identify));      // Capacity exceeds addressable size.
    identify[8] = 32;
    identify[16] = 33;
    assert(!nvme_namespace_blocks(identify));      // Usage exceeds capacity.
    identify[8] = 0;
    identify[16] = 0;
    assert(!nvme_namespace_blocks(identify));      // No usable capacity.
}

int main(void) {
    selects_the_active_format();
    rejects_unsupported_formats();
    reconciles_size_capacity_and_utilization();
    puts("NVMe namespace format checks passed");
}
