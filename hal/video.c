// hal/video.c  |  Check the firmware's screen against the native PCI window.
//
// The same bounds checks run against malformed descriptions on the host.
// Only protect_image maps the result. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "q35/discovery.h"
#include "q35/board.h"

size_t video_span(const struct video_mode *v, const struct machine *state) {
    // The first 2 GiB contain RAM, legacy holes and the protected user
    // address space. Stop below the I/O APIC, VT-d, local APIC and flash.
    // Check the entire aligned window, including the part we never map.
    uint64_t base = state->video_bar;
    if (base < (2ULL << 30) || base > IO_APIC - VGA_BYTES || base % VGA_BYTES
        || !outside_ecam(state->ecam, base, VGA_BYTES)
        || v->base != base || !v->bytes || v->bytes > VGA_BYTES) return 0;
    // The NVMe BAR includes two private MSI-X pages after the doorbells.
    // Also reject a collision beginning just before the framebuffer.
    uint64_t nvme = state->nvme_bar;
    if (!nvme || nvme > UINT64_MAX - 4 * PAGE
        || (nvme < base + VGA_BYTES && base < nvme + 4 * PAGE)) return 0;

    // UEFI format 0 = RGBx bytes, 1 = BGRx bytes. Bit masks (2) need a
    // different packer. Blit-only (3) needs firmware services that ended.
    if (v->format > 1 || !v->width || !v->height || v->stride < v->width) return 0;

    // Count in whole 32-bit pixels. Subtract the final visible row first.
    // Division proves the preceding padded rows fit BEFORE multiplying
    // the supplied dimensions. No padding is required after the last pixel.
    uint64_t pixels = v->bytes / sizeof(uint32_t);
    if (v->width > pixels || v->height - 1 > (pixels - v->width) / v->stride)
        return 0;
    return ((uint64_t)(v->height - 1) * v->stride + v->width) * sizeof(uint32_t);
}
