// hal/q35/timer.c  |  Bound one turn in user mode with the local APIC.
//
// One CPU, with ordinary interrupts masked in the kernel. A saved user
// frame tells the caller whether the tick was delivered. See ../docs/user.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "board.h"
#include "../hal.h"

void arm_slice_timer(void) {
    // APIC offsets count bytes. Each register access here spans four.
    // Divide by 16 (encoding 3). Only the initial count starts this
    // one-shot timer. No wall-clock promise, just a bounded turn on Q35.
    lapic[0x3e0 / 4] = 3;
    lapic[0x320 / 4] = TIMER_VECTOR;
    lapic[0x380 / 4] = 250000;
    if (lapic[0x3e0 / 4] != 3 || lapic[0x320 / 4] != TIMER_VECTOR
        || lapic[0x380 / 4] != 250000) stop("APIC timer");
}

void disarm_slice_timer(void) {
    // Mask delivery (bit 16) before clearing the initial count. The
    // caller acknowledges a delivered tick separately after this stop.
    lapic[0x320 / 4] = TIMER_VECTOR | (1u << 16);
    lapic[0x380 / 4] = 0;
    if (!(lapic[0x320 / 4] & (1u << 16)) || lapic[0x380 / 4] || lapic[0x390 / 4])
        stop("APIC timer cancel");
}
