// hal/video.c  |  Check the firmware's screen against the native PCI window.
//
// The same bounds checks run against malformed descriptions on the host.
// Only protect_image maps the result. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "q35/discovery.h"

size_t video_span(const struct video_mode *v, const struct machine *state) {
    // Stay in the low PCI aperture of this Q35, clear of RAM, PCI
    // configuration space and interrupt controllers. Requiring the exact
    // aligned BAR base also bounds the page rounding in protect_image.
    uint64_t base = state->video_bar;
    if (base < 0x80000000 || base >= 0xb0000000 || base % VGA_BYTES
        || !outside_ecam(state->ecam, base, VGA_BYTES)
        || v->base != base || !v->bytes || v->bytes > VGA_BYTES
        || (state->nvme_bar >= base && state->nvme_bar < base + VGA_BYTES)) return 0;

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
