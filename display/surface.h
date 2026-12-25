// display/surface.h  |  Describe a caller's writable rectangle of pixels.
//
// The caller supplies a checked mapping. All dimensions count pixels.
// See docs/README.md for the difference between stride and width.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stdint.h>

struct surface {
    volatile uint32_t *pixels;
    uint32_t width, height, stride;
    bool red_first; // true for RGBx bytes, false for BGRx
};
