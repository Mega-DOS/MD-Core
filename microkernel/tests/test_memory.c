// microkernel/tests/test_memory.c  |  Check startup accounting on the host.
//
// Physical addresses are numbers here. Only the synthetic firmware map
// occupies host memory. See ../docs/README.md and ../../boot/docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../memory.h"

enum { PAGES = RAM_BYTES / PAGE, HALF = PAGES / 2 };
static const uint64_t high = 1ull << 32, device = 2ull << 32;
static struct memory_profile profile;
static struct handoff boot;
static uint64_t record;

// Leave padding after each descriptor to catch walks by sizeof(region).
static void describe(unsigned index, struct region region) {
    memcpy(boot.map + index * boot.stride, &region, sizeof region);
}

static void fixture(uint64_t base, uint64_t second) {
    profile = (struct memory_profile){
        .banks = {{base, second ? RAM_BYTES / 2 : RAM_BYTES}},
        .holes = {{base + PAGE, 2 * PAGE}},
        .devices = {{device, 2 * PAGE}},
    };
    boot = (struct handoff){
        .map_version = 1, .stride = sizeof(struct region) + 8,
        .image = base + 4 * PAGE, .image_bytes = 16 * PAGE,
    };
    record = boot.image + PAGE - 8;
    struct region regions[] = {
        {.type = 0, .base = base, .pages = 1},
        // Loader pages [3, 22) include three pages outside the image.
        {.type = 1, .base = base + 3 * PAGE, .pages = 6},
        {.type = 2, .base = base + 9 * PAGE, .pages = 13},
        {.type = 7, .base = base + 22 * PAGE, .pages = 3, .attributes = 1ull << 63},
        {.type = 7, .base = base + 25 * PAGE, .pages = HALF - 25},
        {.type = 7, .base = base + RAM_BYTES / 2, .pages = HALF},
        {.type = 11, .base = device, .pages = 2},
    };
    if (second) {
        profile.banks[1] = (struct span){second, RAM_BYTES / 2};
        regions[5].base = second;
    }
    boot.map_bytes = sizeof regions / sizeof *regions * boot.stride;
    for (unsigned i = 0; i < boot.map_bytes / boot.stride; ++i)
        describe(i, regions[i]);
}

static void accept(void) {
    struct ledger counts;
    assert(memory_account(&boot, record, &profile, &counts));
    assert(counts.total == PAGES && counts.free == PAGES - 25);
    // Reserved + hole + loader surplus + runtime. The handoff and its
    // map are already in the image and consume no additional frames.
    assert(counts.image == 16 && counts.retained == 1 + 2 + 3 + 3);
}

static void reject_and_reset(void) {
    struct ledger counts = {1, 2, 3, 4};
    assert(!memory_account(&boot, record, &profile, &counts));
    assert(counts.total == 1 && counts.free == 2 && counts.image == 3 && counts.retained == 4);
    fixture(0, 0);
}

int main(void) {
    fixture(high, 0);
    accept();
    fixture(0, high);
    accept();
    fixture(0, 0);
    accept();
    record = boot.image + boot.image_bytes - sizeof boot;
    accept();
    record += 8; // Only the tail of the embedded map falls outside.
    reject_and_reset();
    record = boot.image - 8;
    reject_and_reset();
    record = UINT64_MAX - 7;
    reject_and_reset();

    // ArmVirt appends low MMIO after high RAM. Descriptor order is
    // unrelated to ownership. Overlaps must still fail in that order.
    struct region first;
    memcpy(&first, boot.map, sizeof first);
    describe(0, (struct region){.type = 11, .base = device, .pages = 2});
    describe(6, first);
    accept();
    describe(6, (struct region){.type = 11, .base = device, .pages = 2});
    reject_and_reset();
    boot.map_bytes--;
    reject_and_reset();
    boot.map_bytes = (MAP_BYTES / boot.stride + 1) * boot.stride;
    reject_and_reset();
    boot.stride = 0;
    reject_and_reset();
    boot.stride = 32;
    reject_and_reset();
    boot.stride = 42;
    reject_and_reset();
    boot.map_version++;
    reject_and_reset();

    boot.image_bytes = UINT64_MAX - boot.image + 1;
    reject_and_reset();
    boot.image_bytes--;
    reject_and_reset();
    profile.holes[1] = (struct span){9 * PAGE, PAGE};
    describe(2, (struct region){.type = 2, .base = 10 * PAGE, .pages = 12});
    reject_and_reset(); // Missing image page.
    describe(2, (struct region){.type = 7, .base = 9 * PAGE, .pages = 13});
    reject_and_reset(); // Fully covered, wrong owner.
    describe(2, (struct region){.type = 2, .base = 8 * PAGE, .pages = 14});
    reject_and_reset(); // Overlapping loader ranges.
    describe(6, (struct region){.type = 11, .base = UINT64_MAX - PAGE + 1, .pages = 1});
    reject_and_reset();
    describe(6, (struct region){.type = 11, .base = device, .pages = UINT64_MAX / PAGE + 3});
    reject_and_reset();
    describe(6, (struct region){.type = 11, .base = device + PAGE, .pages = 2});
    reject_and_reset(); // Starts inside the aperture but ends outside.
    describe(6, (struct region){.type = 7, .base = device, .pages = 2});
    reject_and_reset();

    profile.devices[0].bytes = UINT64_MAX - device + 1;
    reject_and_reset();
    profile.holes[0].bytes = PAGE;
    reject_and_reset();
    profile.holes[0].bytes = 3 * PAGE;
    reject_and_reset();
    profile.banks[0].bytes -= PAGE;
    describe(5, (struct region){.type = 7, .base = RAM_BYTES / 2, .pages = HALF - 1});
    reject_and_reset(); // Internally consistent, but short of 128 MiB.
    fixture(0, high);
    profile.banks[1].base = RAM_BYTES / 2 - PAGE;
    describe(5, (struct region){.type = 7, .base = profile.banks[1].base, .pages = HALF});
    reject_and_reset();
    puts("startup memory accounting passed");
}
