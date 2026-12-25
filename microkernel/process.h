// microkernel/process.h  |  One bounded Stage 0 execution slot.
//
// Only the trusted monitor requests a launch. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "../hal/user.h"

enum outcome { REFUSED, EXITED, FAULTED };
enum fixture { SIMPLE, DENIED, SPINNER };
extern unsigned process_ticks;
extern uintptr_t fault_address;
enum outcome process_test(const struct machine *state, enum fixture test, uintptr_t scratch);
