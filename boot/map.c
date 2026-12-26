// boot/map.c  |  Walk only complete descriptors in a saved UEFI map.
//
// The private handoff includes every descriptor byte. Firmware can add
// padding after the prefix we understand. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "map.h"
#include "../microkernel/memory.h"

size_t map_count(const struct handoff *boot) {
    // Keep each 64-bit physical address naturally aligned. Firmware
    // padding may extend a descriptor by whole eight-byte slots.
    if (boot->map_version != 1 || boot->stride < sizeof(struct region)
        || (boot->stride & 7) || boot->map_bytes > sizeof boot->map
        || boot->map_bytes % boot->stride) return 0;
    return boot->map_bytes / boot->stride;
}

void map_entry(const struct handoff *boot, size_t index, struct region *out) {
    // Caller limits index to map_count. Only copy the known prefix.
    __builtin_memcpy_inline(out, boot->map + index * boot->stride, sizeof *out);
}

static enum backing ownership(const struct region *out) {
    if (out->type == 11 || out->type == 12) return DEVICE;
    if (out->type == 0) return RESERVED; // May also describe a PCI aperture.
    // EFI_MEMORY_RUNTIME overrides a nominally available type.
    if (out->attributes >> 63) return RETAINED;
    if (out->type == 7) return CONVENTIONAL;
    if (out->type == 1 || out->type == 2) return LOADER;
    return RETAINED;
}

bool map_extent(const struct handoff *boot, size_t index, struct span *range, enum backing *owner) {
    if (index >= map_count(boot)) return false;
    struct region d;
    map_entry(boot, index, &d);
    // Validate both the page-to-byte conversion and the exclusive end.
    if (d.base % PAGE || !d.pages || d.pages > (UINT64_MAX - d.base) / PAGE) return false;
    *range = (struct span){d.base, d.pages * PAGE};
    *owner = ownership(&d);
    return true;
}

bool map_confirms(const struct handoff *boot, uint64_t base, uint64_t bytes, enum firmware_use use) {
    for (size_t i = 0, count = map_count(boot); i < count; ++i) {
        struct region d;
        map_entry(boot, i, &d);
        uint64_t size = d.pages * PAGE;
        if (use == ACPI_TABLE) {
            // ACPI reclaim and NVS remain intact throughout startup. Do
            // not use a partial header at the edge of either descriptor.
            if ((d.type == 9 || d.type == 10) && base >= d.base
                && bytes <= size && base - d.base <= size - bytes) return true;
        } else if (d.base == base && size == bytes) {
            return use == RESERVED_WINDOW ? d.type == 0 : d.type == 11;
        }
    }
    return false;
}

size_t map_tree_bytes(const struct handoff *boot) {
    uint64_t base = boot->platform_table;
    // The firmware must put the FDT on an eight-byte boundary so its
    // aligned 64-bit reservation map stays aligned in physical memory.
    if (!base || base % 8) return 0;
    size_t count = map_count(boot), found = count;
    struct span tree = {};
    for (size_t i = 0; i < count; ++i) {
        struct span s;
        enum backing owner;
        if (!map_extent(boot, i, &s, &owner)) return 0;
        if (base < s.base || base - s.base >= s.bytes) continue;
        struct region d;
        map_entry(boot, i, &d);
        // ArmVirt supplies EfiBootServicesData. Also accept an ACPI
        // reclaim allocation. Bit 63 (EFI_MEMORY_RUNTIME) keeps memory
        // under runtime ownership, outside this temporary contract.
        if ((d.type != 4 && d.type != 9) || d.attributes >> 63 || found != count) return 0;
        found = i;
        tree = (struct span){base, s.bytes - (base - s.base)};
    }
    if (found == count) return 0;
    // A conflicting descriptor could cover just the tail of the blob.
    for (size_t i = 0; i < count; ++i) {
        if (i == found) continue;
        struct span s;
        enum backing owner;
        if (!map_extent(boot, i, &s, &owner) ||
            (tree.base < s.base + s.bytes && s.base < base + tree.bytes)) return 0;
    }
    return tree.bytes;
}
