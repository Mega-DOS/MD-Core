// microkernel/memory.c  |  Reconcile installed RAM with the final firmware map.
//
// The board owns physical placement. Firmware describes ownership. Count
// every page once before publishing any totals. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "memory.h"
#include "../boot/map.h"

#define COUNT(a) (sizeof(a) / sizeof *(a))

// A validated half-open range has a representable first byte past its end.
static bool valid(struct span s) {
    return s.bytes && !((s.base | s.bytes) % PAGE) && s.bytes <= UINT64_MAX - s.base;
}

static bool sorted(const struct span *ranges, size_t count) {
    uint64_t last = 0;
    bool ended = false;
    for (size_t i = 0; i < count; ++i) {
        struct span s = ranges[i];
        if (!s.bytes && !s.base) { ended = true; continue; }
        if (ended || !valid(s) || s.base < last) return false;
        last = s.base + s.bytes;
    }
    return true;
}

static bool inside(const struct span *ranges, size_t count, struct span s) {
    for (size_t i = 0; i < count; ++i)
        if (ranges[i].base <= s.base && ranges[i].base + ranges[i].bytes >= s.base + s.bytes)
            return true;
    return false;
}

static uint64_t overlap(struct span a, struct span b) {
    uint64_t low = a.base > b.base ? a.base : b.base;
    uint64_t high = a.base + a.bytes;
    if (high > b.base + b.bytes) high = b.base + b.bytes;
    return high > low ? high - low : 0;
}

bool memory_account(const struct handoff *boot, uint64_t record_address,
                    const struct memory_profile *p, struct ledger *result) {
    struct span image = {boot->image, boot->image_bytes};
    // The record can start within a page. Test its whole extent without
    // adding untrusted addresses. Its backing is already part of the image.
    if (!valid(image) || record_address < image.base || image.bytes < sizeof *boot
        || record_address - image.base > image.bytes - sizeof *boot) return false;
    if (!sorted(p->banks, COUNT(p->banks)) || !sorted(p->holes, COUNT(p->holes))
        || !sorted(p->devices, COUNT(p->devices))
        || !sorted(p->reserved, COUNT(p->reserved))) return false;

    struct ledger sum = {};
    for (unsigned i = 0; i < COUNT(p->banks); ++i) {
        struct span bank = p->banks[i];
        if (bank.bytes > RAM_BYTES) return false;
        sum.total += bank.bytes / PAGE;
        for (unsigned j = 0; j < COUNT(p->devices); ++j)
            if (overlap(bank, p->devices[j])) return false;
    }
    if (sum.total != RAM_BYTES / PAGE) return false;

    uint64_t covered = 0;
    for (unsigned i = 0; i < COUNT(p->holes) && p->holes[i].bytes; ++i) {
        if (!inside(p->banks, COUNT(p->banks), p->holes[i])) return false;
        covered += p->holes[i].bytes / PAGE;
    }
    for (unsigned i = 0; i < COUNT(p->reserved) && p->reserved[i].bytes; ++i) {
        struct span reservation = p->reserved[i];
        if (!inside(p->banks, COUNT(p->banks), reservation)
            || overlap(reservation, image)) return false;
        for (unsigned j = 0; j < COUNT(p->holes); ++j)
            if (overlap(reservation, p->holes[j])) return false;
        covered += reservation.bytes / PAGE;
    }

    uint64_t highest = 0;
    for (size_t i = 0, n = map_count(boot); i < n; ++i) {
        struct span s;
        enum backing owner;
        if (!map_extent(boot, i, &s, &owner)) return false;
        // ArmVirt can append low device windows after high RAM. Above
        // the previous high-water mark overlap is impossible. Below it,
        // compare with every earlier descriptor in the bounded copy.
        if (s.base < highest) {
            for (size_t j = 0; j < i; ++j) {
                struct span prior;
                enum backing ignored;
                if (!map_extent(boot, j, &prior, &ignored) || overlap(s, prior)) return false;
            }
        }
        if (highest < s.base + s.bytes) highest = s.base + s.bytes;
        // A PCI aperture can be marked reserved or MMIO. Neither kind
        // contributes to installed memory when it is outside the banks.
        if (!inside(p->banks, COUNT(p->banks), s)) {
            if ((owner != RESERVED && owner != DEVICE)
                || !inside(p->devices, COUNT(p->devices), s)) return false;
            continue;
        }
        if (owner == DEVICE) return false;
        for (unsigned j = 0; j < COUNT(p->holes); ++j)
            if (overlap(s, p->holes[j])) return false;
        // Reservations already count toward coverage. Only the rest of
        // this descriptor can add coverage or conventional pages.
        uint64_t pages = s.bytes / PAGE;
        for (unsigned j = 0; j < COUNT(p->reserved) && p->reserved[j].bytes; ++j)
            pages -= overlap(s, p->reserved[j]) / PAGE;
        covered += pages;
        if (owner == CONVENTIONAL) sum.free += pages;
        if (owner == LOADER) sum.image += overlap(s, image) / PAGE;
    }
    // All counted extents are disjoint subsets of the declared banks.
    // Equality therefore proves coverage even across split loader records.
    if (covered != sum.total || sum.image != image.bytes / PAGE) return false;
    sum.retained = sum.total - sum.free - sum.image;
    *result = sum;
    return true;
}
