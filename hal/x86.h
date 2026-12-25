// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
#pragma once
#include <stdint.h>

static inline void out8(uint16_t port, uint8_t value) {
    __asm__ volatile("outb %0,%w1" :: "a"(value), "d"(port));
}

static inline uint8_t in8(uint16_t port) {
    uint8_t value;
    __asm__ volatile("inb %w1,%0" : "=a"(value) : "d"(port));
    return value;
}

static const uintptr_t IO_APIC = 0xfec00000, LOCAL_APIC = 0xfee00000;
enum { SERIAL_VECTOR = 0x44 };
