// microkernel/process.h  |  One bounded Stage 0 execution slot.
//
// Only the trusted monitor requests a launch. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "../hal/user.h"

enum outcome { REFUSED, EXITED, FAULTED, SUSPENDED };
enum fixture { SIMPLE, DENIED, SPINNER };
extern unsigned process_ticks;
extern uintptr_t fault_address;
bool process_stopped(void);
bool process_resumable(const struct machine *state);
void process_abort(void);
enum outcome process_continue(const struct machine *state);
struct nvme_report;
const struct nvme_report *process_driver(const struct machine *state, unsigned mode, uint64_t lba);
enum outcome process_run(const struct machine *state, unsigned entry);
enum outcome process_test(const struct machine *state, enum fixture test, uintptr_t scratch);
