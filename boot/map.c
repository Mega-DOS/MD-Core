// boot/map.c  |  Walk only complete descriptors in a saved UEFI map.
//
// The private handoff includes every descriptor byte. Firmware can add
// padding after the prefix we understand. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "map.h"

size_t map_count(const struct handoff *boot) {
    if (boot->map_version != 1 || boot->stride < sizeof(struct region)
        || (boot->stride & 7) || boot->map_bytes > sizeof boot->map
        || boot->map_bytes % boot->stride) return 0;
    return boot->map_bytes / boot->stride;
}

enum backing map_entry(const struct handoff *boot, size_t index, struct region *out) {
    // Caller limits index to map_count. Only copy the known prefix.
    __builtin_memcpy_inline(out, boot->map + index * boot->stride, sizeof *out);
    if (out->type == 11 || out->type == 12) return DEVICE;
    if (out->type == 0) return RESERVED; // May also describe a PCI aperture.
    // EFI_MEMORY_RUNTIME overrides a nominally available type.
    if (out->attributes >> 63) return RETAINED;
    if (out->type == 7) return CONVENTIONAL;
    if (out->type == 1 || out->type == 2) return LOADER;
    return RETAINED;
}
