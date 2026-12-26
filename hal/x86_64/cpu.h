// hal/x86_64/cpu.h  |  Execute native instructions for the selected board.
//
// The caller chooses the device register, transfer width and ordering
// point. Assume one Nehalem CPU. See ../docs/README.md and ../docs/dma.md.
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

// Read IA32_APIC_BASE only with both MSR and APIC support.
static inline unsigned cpu_apic_id(uint64_t *base) {
    uint32_t leaf = 0, ebx, edx;
    __asm__ volatile("cpuid" : "+a"(leaf) :: "rbx", "rcx", "rdx");
    if (!leaf) return 256;
    leaf = 1;
    __asm__ volatile("cpuid" : "+a"(leaf), "=b"(ebx), "=d"(edx) :: "rcx");
    if ((edx & 0x220) != 0x220) return 256;
    __asm__ volatile("rdmsr" : "=a"(leaf), "=d"(edx) : "c"(0x1b));
    *base = (uint64_t)edx << 32 | leaf;
    return ebx >> 24;
}

// The extended leaf limit must cover the physical-width leaf before
// using its low byte to bound a firmware-assigned register aperture.
static inline unsigned cpu_physical_bits(void) {
    uint32_t leaf = 0x80000000u;
    __asm__ volatile("cpuid" : "+a"(leaf) :: "rbx", "rcx", "rdx");
    if (leaf < 0x80000008u) return 0;
    leaf = 0x80000008u;
    __asm__ volatile("cpuid" : "+a"(leaf) :: "rbx", "rcx", "rdx");
    return leaf & 255;
}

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

// Caller supplies a cache-line-aligned table. CLFLUSH writes back and
// invalidates one line. Follow the last table with a fence before use.
static inline void cpu_flush_lines(const void *table, size_t bytes) {
    for (size_t i = 0; i < bytes; i += 64) // Nehalem cache line
        __asm__ volatile("clflush (%0)" :: "r"((const uint8_t *)table + i) : "memory");
}
