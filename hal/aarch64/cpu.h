// hal/aarch64/cpu.h  |  Inspect entry and park this one AArch64 CPU.
//
// The checkpoint has no scheduler or interrupt handlers. WFE may wake
// spuriously, so stay in the loop. See ../../boot/docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stdint.h>

static inline uintptr_t cpu_stack(void) {
    uintptr_t sp;
    __asm__ volatile("mov %0, sp" : "=r"(sp));
    return sp;
}

static inline uint64_t cpu_level(void) {
    uint64_t el;
    __asm__ volatile("mrs %0, CurrentEL" : "=r"(el));
    return el >> 2; // CurrentEL holds the exception level at bits 3:2.
}

[[noreturn]] static inline void cpu_halt(void) {
    for (;;) __asm__ volatile("wfe" ::: "memory");
}
