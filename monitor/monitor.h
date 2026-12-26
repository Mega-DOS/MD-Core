// monitor/monitor.h  |  Declare the kernel's one-way entry to the developer console.
//
// The kernel owns both arguments for the entire session. See docs/README.md
// for the command loop and the state it may inspect.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "../hal/console.h"

[[noreturn]] void monitor(const struct handoff *boot, const struct machine *state);
