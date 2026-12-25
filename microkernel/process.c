// microkernel/process.c  |  Give one unprivileged program a private lifetime.
//
// The image owns the pages before and after the launch. There is no
// allocator, shared heap or implicit device access. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "process.h"

uintptr_t fault_address;
unsigned process_ticks;
alignas(PAGE) static uint8_t stack[PAGE];
// A5 MDLP launch header. The reserved fields, grant and argument
// counts and the rest of the page start at zero. Three user pages.
alignas(PAGE) static const struct {
    uint32_t magic;
    uint16_t version, header;
    uint32_t length, flags;
    uint64_t minimum, maximum;
    uint32_t grants, arguments;
    uint64_t reserved;
    uint8_t padding[PAGE - 48];
} record = {0x504c444d, 1, 48, 48, 0, 3 * PAGE, 3 * PAGE, 0, 0, 0, {}};
static_assert(sizeof record == PAGE);

static void clear(void *p, size_t size) {
    volatile uint8_t *bytes = p;
    while (size--) *bytes++ = 0;
}

static bool progressed(uint64_t last) {
    // The loop never yields. Each preemption must find a larger counter
    // and the original marker both in RBX and on the private user stack.
    uint64_t marker;
    __builtin_memcpy(&marker, stack + PAGE - 8, 8);
    uint64_t ip = user_cpu.rip - USER_TEXT;
    return (ip == 6 || ip == 9 || ip == 14) && user_cpu.rsp == USER_TOP - 8
        && user_cpu.rbx == 0x12345678 && marker == user_cpu.rbx && user_cpu.rax > last;
}

static enum outcome execute(const struct machine *state, unsigned entry, bool spinner) {
    clear(&user_cpu, sizeof user_cpu);
    user_cpu.cs = USER_CS;
    user_cpu.ss = USER_SS;
    user_cpu.rip = USER_TEXT + entry;
    user_cpu.rsp = USER_TOP;
    user_cpu.flags = 0x202; // Fixed bit 1, IF on and no I/O privilege.
    user_cpu.rcx = USER_RECORD;
    user_cpu.rdx = 48;
    user_map(state, &record, (uintptr_t)stack);
    process_ticks = 0;
    uint64_t last = 0;
    for (;;) {
        user_slice();
        if (user_cpu.vector != USER_TIMER) break;
        if (!spinner || !progressed(last) || ++process_ticks > 4) break;
        last = user_cpu.rax;
        // Ask the loop to take its fault path after the fourth resume.
        // Do not edit any saved register, flags or instruction pointer.
        if (process_ticks == 4) stack[PAGE - 24] = 1;
    }
    if (user_cpu.vector == 14)
        __asm__ volatile("mov %%cr2, %0" : "=r"(fault_address));
    user_unmap();
    clear(user_code, PAGE);
    clear(stack, PAGE);
    return user_cpu.vector == USER_EXIT ? EXITED : FAULTED;
}

enum outcome process_test(const struct machine *state, enum fixture test, uintptr_t scratch) {
    if (!user_ready(state)) return REFUSED;
    if (test == SPINNER) {
        // MOV EBX,marker / PUSH RBX / INC RAX / CMP byte [RSP-16],0
        // / JE back to INC / UD2. UD2 deliberately raises exception 6.
        static const uint8_t spin[] = {
            0xbb,0x78,0x56,0x34,0x12, 0x53, 0x48,0xff,0xc0,
            0x80,0x7c,0x24,0xf0,0, 0x74,0xf6, 0x0f,0x0b
        };
        __builtin_memcpy(user_code, spin, sizeof spin);
        return execute(state, 0, true);
    }
    if (test == DENIED) {
        // MOVABS RAX,scratch, then MOV byte [RAX],A5. This page is
        // writable by the monitor but has no user permission. If the
        // CPU ever allows that store, INT 80h makes the failure visible.
        static const uint8_t attempt[] = {
            0x48, 0xb8, 0,0,0,0,0,0,0,0, 0xc6, 0x00, 0xa5, 0xcd, 0x80
        };
        __builtin_memcpy(user_code, attempt, sizeof attempt);
        __builtin_memcpy(user_code + 2, &scratch, 8);
        return execute(state, 0, false);
    }
    // MOV AX,CS followed by INT 80h. The process returns its own code
    // selector through RAX. The CPU records the selector independently.
    static const uint8_t simple[] = {0x66, 0x8c, 0xc8, 0xcd, 0x80};
    __builtin_memcpy(user_code, simple, sizeof simple);
    return execute(state, 0, false);
}
