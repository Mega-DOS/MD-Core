// hal/q35/board.h  |  Name the kernel vectors and reserved PCI boundaries on Q35.
//
// The x64 trap stub needs the timer vector before it can use C. The rest
// describes the board's identity mappings. See ../docs/README.md and
// ../docs/driver-dma.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once

// A stale timer interrupt can arrive while the monitor sleeps. switch.S
// acknowledges it directly, preserving the interrupted kernel registers.
#define TIMER_VECTOR 80

#ifndef __ASSEMBLER__
#include <stdint.h>

// These are Q35 PCI allocation limits. Controller addresses come from
// the MADT and the CPU's APIC base MSR, even inside the chipset hole.
static const uintptr_t CHIPSET_START = 0xfec00000, MSI_START = 0xfee00000;
extern volatile uint32_t *apic_eoi;
extern volatile uint32_t *lapic;
enum { KEYBOARD_VECTOR = 0x41, SERIAL_VECTOR = 0x44, SPURIOUS_VECTOR = 0xff };

// BAR0 exposes registers and doorbells before private MSI-X state.
// Bus mastering (PCI command bit 2) must be clear before user launch.
enum { NVME_REGISTER_PAGES = 2, BUS_MASTER = 1 << 2 };

static inline void acknowledge_interrupt(void) {
    *apic_eoi = 0;
}

void arm_slice_timer(void);
void disarm_slice_timer(void);
void quiesce_console(void);
[[noreturn]] void wrong_board(void);
#endif
