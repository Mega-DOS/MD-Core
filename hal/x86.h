// hal/x86.h  |  Describe the two ways this board reaches device registers.
//
// Use port instructions for the UART and PCI configuration. The interrupt
// controllers have memory addresses instead. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stdint.h>

// Clang's inline assembly uses numbered operands. "a" selects AL for the
// byte and "d" selects DX for the port. %w1 asks for the 16-bit spelling of
// operand 1. OUT consumes both inputs. IN writes operand 0 (the "=" below).
// volatile keeps the port access even when C ignores the returned value.
static inline void out8(uint16_t port, uint8_t value) {
    __asm__ volatile("outb %0,%w1" :: "a"(value), "d"(port));
}

static inline uint8_t in8(uint16_t port) {
    uint8_t value;
    __asm__ volatile("inb %w1,%0" : "=a"(value) : "d"(port));
    return value;
}

// Keep these physical addresses pointer-sized. A signed 32-bit value
// would sign-extend 0xfee00000 to 0xfffffffffee00000 and miss the mapping.
static const uintptr_t IO_APIC = 0xfec00000, LOCAL_APIC = 0xfee00000;
void quiesce_console(void);
enum { KEYBOARD_VECTOR = 0x41, SERIAL_VECTOR = 0x44 };
