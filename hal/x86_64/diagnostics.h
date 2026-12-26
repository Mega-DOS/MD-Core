// hal/x86_64/diagnostics.h  |  Interpret a copy of the x64 user registers.
//
// Only the monitor's x64 presentation needs these fields. They cannot
// restore the interrupted program. See ../docs/user.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "../execution.h"

struct x64_diagnostics {
    uint64_t cs, rip, rsp, rax, rbx, rcx, rdx, flags, vector, error;
};
static_assert(sizeof(struct x64_diagnostics) == sizeof(struct cpu_diagnostics));

static inline struct x64_diagnostics x64_decode(const struct cpu_diagnostics *copy) {
    // A byte array need not be aligned for a register-sized load.
    struct x64_diagnostics values;
    __builtin_memcpy_inline(&values, copy->bytes, sizeof values);
    return values;
}
