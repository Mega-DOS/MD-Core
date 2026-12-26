// hal/x86_64/cpu.h  |  Execute native instructions for the selected board.
//
// The caller chooses the device register, transfer width and ordering
// point. One checked long-mode CPU. See ../docs/README.md and ../docs/dma.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stddef.h>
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

static inline void out16(uint16_t port, uint16_t value) {
    __asm__ volatile("outw %0,%w1" :: "a"(value), "d"(port));
}

static inline void out32(uint16_t port, uint32_t value) {
    __asm__ volatile("outl %0,%w1" :: "a"(value), "d"(port));
}

static inline uint32_t in32(uint16_t port) {
    uint32_t value;
    __asm__ volatile("inl %w1,%0" : "=a"(value) : "d"(port));
    return value;
}

// Established once during native takeover, before device or table use.
void cpu_start(void);
unsigned cpu_apic_id(uint64_t *base);
unsigned cpu_physical_bits(void);
bool cpu_addressable(uintptr_t base, size_t bytes);
bool cpu_root_active(uintptr_t root);

static inline void cpu_pause(void) {
    __asm__ volatile("pause");
}

static inline void cpu_mask_interrupts(void) {
    __asm__ volatile("cli" ::: "memory");
}

static inline void cpu_wait(void) {
    // Starting with interrupts masked, STI defers delivery until after
    // the next instruction. Keep HLT adjacent so a byte cannot wake us
    // just before we sleep. CLI restores exclusive polling on return.
    __asm__ volatile("sti; hlt; cli" ::: "memory");
}

[[noreturn]] static inline void cpu_halt(void) {
    for (;;) __asm__ volatile("cli; hlt");
}

// MFENCE orders CPU stores before a device sees a new table or command.
// The memory clobber keeps the compiler on the same side of that fence.
static inline void dma_fence(void) {
    __asm__ volatile("mfence" ::: "memory");
}

// Only aligned DMA tables. The CPU chooses its advertised stride.
void cpu_flush_lines(const void *table, size_t bytes);
