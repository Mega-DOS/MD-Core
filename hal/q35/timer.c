// hal/q35/timer.c  |  Bound one turn in user mode with the local APIC.
//
// One CPU, with ordinary interrupts masked in the kernel. A saved user
// frame tells the caller whether the tick was delivered. See ../docs/user.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "board.h"

void arm_slice_timer(void) {
    volatile uint32_t *apic = (volatile uint32_t *)LOCAL_APIC;
    // APIC offsets count bytes. Each register access here spans four.
    // Divide by 16 (encoding 3). Only the initial count starts this
    // one-shot timer. No wall-clock promise, just a bounded turn on Q35.
    apic[0x3e0 / 4] = 3;
    apic[0x320 / 4] = TIMER_VECTOR;
    apic[0x380 / 4] = 250000;
}

void disarm_slice_timer(void) {
    volatile uint32_t *apic = (volatile uint32_t *)LOCAL_APIC;
    // Mask delivery (bit 16) before clearing the initial count. The
    // caller acknowledges a delivered tick separately after this stop.
    apic[0x320 / 4] = TIMER_VECTOR | (1u << 16);
    apic[0x380 / 4] = 0;
}
