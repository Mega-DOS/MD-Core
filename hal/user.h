// hal/user.h  |  Integer-only x64 boundary for one Stage 0 process.
//
// Only HAL and Process include this internal CPU contract. Monitor sees
// copied Process results and cannot modify a parked frame. See docs/user.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "hal.h"
enum { USER_TEXT = 0x40001000, USER_RECORD = 0x40003000,
       USER_STACK = 0x40005000, USER_TOP = USER_STACK + PAGE,
       USER_CS = 0x33, USER_SS = 0x2b, USER_EXIT = 0x80, USER_STREAM = 0x81, USER_TIMER = 0x50 };
// Match switch.S. IRETQ consumes the last five fields in this order.
struct cpu_frame {
    uint64_t rax, rbx, rcx, rdx, rbp, rsi, rdi, r8, r9, r10, r11, r12, r13, r14, r15;
    uint64_t vector, error, rip, cs, flags, rsp, ss;
    // These selectors are outside the frame pushed by the CPU.
    uint16_t ds, es, fs, gs;
};
static_assert(sizeof(struct cpu_frame) == 23 * 8 && offsetof(struct cpu_frame, rip) == 136);
static_assert(offsetof(struct cpu_frame, ds) == 176 && offsetof(struct cpu_frame, gs) == 182);
extern struct cpu_frame user_cpu;
extern uint8_t user_code[PAGE];
bool user_ready(const struct machine *state);
void user_map(const struct machine *state, const void *record, uintptr_t stack);
void user_unmap(void);
void driver_bind(const struct machine *state, uintptr_t report, bool io);
void driver_unbind(const struct machine *state);
void user_enter(void);
void user_slice(void);
