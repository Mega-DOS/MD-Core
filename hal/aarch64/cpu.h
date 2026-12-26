// hal/aarch64/cpu.h  |  Inspect entry and park this one AArch64 CPU.
//
// The checkpoint has no scheduler or interrupt handlers. WFE may wake
// spuriously, so stay in the loop. See ../../boot/docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "translation.h"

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

// AT checks access at our own privilege level without issuing a device
// read or write. ISB makes each translation result visible to MRS.
// This native checkpoint has masked exceptions and one CPU, so PAR_EL1
// remains ours between the translation and its readback.
static inline bool cpu_device_page(uintptr_t address) {
    uint64_t read, write;
    switch (cpu_level()) {
    case 1:
        __asm__ volatile("at s1e1r, %1\nisb\nmrs %0, par_el1" : "=r"(read) : "r"(address) : "memory");
        __asm__ volatile("at s1e1w, %1\nisb\nmrs %0, par_el1" : "=r"(write) : "r"(address) : "memory");
        break;
    case 2:
        __asm__ volatile("at s1e2r, %1\nisb\nmrs %0, par_el1" : "=r"(read) : "r"(address) : "memory");
        __asm__ volatile("at s1e2w, %1\nisb\nmrs %0, par_el1" : "=r"(write) : "r"(address) : "memory");
        break;
    default:
        return false;
    }
    return arm_device_page(address, read) && arm_device_page(address, write);
}

[[noreturn]] static inline void cpu_halt(void) {
    for (;;) __asm__ volatile("wfe" ::: "memory");
}
