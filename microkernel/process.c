// microkernel/process.c  |  Give one unprivileged program a private lifetime.
//
// The image owns the pages before and after the launch. There is no
// allocator, shared heap or implicit device access. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "process.h"

uintptr_t fault_address;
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

static enum outcome execute(const struct machine *state, unsigned entry) {
    clear(&user_cpu, sizeof user_cpu);
    user_cpu.cs = USER_CS;
    user_cpu.ss = USER_SS;
    user_cpu.rip = USER_TEXT + entry;
    user_cpu.rsp = USER_TOP;
    user_cpu.flags = 0x202; // Fixed bit 1, IF on and no I/O privilege.
    user_cpu.rcx = USER_RECORD;
    user_cpu.rdx = 48;
    user_map(state, &record, (uintptr_t)stack);
    user_enter();
    if (user_cpu.vector == 14)
        __asm__ volatile("mov %%cr2, %0" : "=r"(fault_address));
    user_unmap();
    clear(user_code, PAGE);
    clear(stack, PAGE);
    return user_cpu.vector == USER_EXIT ? EXITED : FAULTED;
}

enum outcome process_test(const struct machine *state, enum fixture test, uintptr_t scratch) {
    if (!user_ready(state)) return REFUSED;
    if (test == DENIED) {
        // MOVABS RAX,scratch, then MOV byte [RAX],A5. This page is
        // writable by the monitor but has no user permission. If the
        // CPU ever allows that store, INT 80h makes the failure visible.
        static const uint8_t attempt[] = {
            0x48, 0xb8, 0,0,0,0,0,0,0,0, 0xc6, 0x00, 0xa5, 0xcd, 0x80
        };
        __builtin_memcpy(user_code, attempt, sizeof attempt);
        __builtin_memcpy(user_code + 2, &scratch, 8);
        return execute(state, 0);
    }
    // MOV AX,CS followed by INT 80h. The process returns its own code
    // selector through RAX. The CPU records the selector independently.
    static const uint8_t simple[] = {0x66, 0x8c, 0xc8, 0xcd, 0x80};
    __builtin_memcpy(user_code, simple, sizeof simple);
    return execute(state, 0);
}
