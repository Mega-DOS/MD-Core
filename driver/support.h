// driver/support.h  |  Direct operations available to an unprivileged driver.
//
// These operations do not grant pages, touch translation tables or stop
// a device. See docs/README.md for the DMA and mapping assumptions.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stdint.h>

// Order prior RAM and device accesses before subsequent accesses of
// either kind. This assumes coherent DMA and suitable memory attributes.
void driver_order(void);
// Hint that we are spinning. No ordering, waiting or scheduling guarantee.
void driver_relax(void);
// Supply the full status to the target exit gate. Never return to the caller.
[[noreturn]] void driver_exit(uint64_t status);
