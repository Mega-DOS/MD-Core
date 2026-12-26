// hal/q35/board.h  |  Pin the interrupt routes and device windows on Q35.
//
// The x64 trap stub needs two constants before it can use C. The rest
// describes the board's identity mappings. See ../docs/README.md and
// ../docs/driver-dma.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once

// A stale timer interrupt can arrive while the monitor sleeps. switch.S
// acknowledges it directly, preserving the interrupted kernel registers.
#define APIC_EOI_ADDRESS 0xfee000b0
#define TIMER_VECTOR 80

#ifndef __ASSEMBLER__
#include <stdint.h>

// Keep physical addresses pointer-sized. A signed 32-bit value would
// sign-extend 0xfee00000 to 0xfffffffffee00000 and miss the mapping.
static const uintptr_t IO_APIC = 0xfec00000, LOCAL_APIC = APIC_EOI_ADDRESS - 0xb0;
static const uintptr_t VTD_BASE = 0xfed90000, NVME_BAR = 0x800000000ULL;
enum { KEYBOARD_VECTOR = 0x41, SERIAL_VECTOR = 0x44, SPURIOUS_VECTOR = 0xff };

// BAR0 exposes registers and doorbells before the two MSI-X pages.
// Bus mastering (PCI command bit 2) must be clear before user launch.
enum { NVME_REGISTER_PAGES = 2, BUS_MASTER = 1 << 2 };

static inline void acknowledge_interrupt(void) {
    *(volatile uint32_t *)APIC_EOI_ADDRESS = 0;
}

void arm_slice_timer(void);
void disarm_slice_timer(void);
void quiesce_console(void);
#endif
