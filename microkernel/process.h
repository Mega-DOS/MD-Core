// microkernel/process.h  |  Report one Stage 0 Process lifetime.
//
// Monitor receives values copied after a transition, never the live CPU
// frame or executable page. A driver report is available only after HAL
// retirement succeeds. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "../hal/execution.h"
#include "../driver/nvme.h"

enum outcome { REFUSED, EXITED, FAULTED, SUSPENDED };

// This is a value snapshot. It cannot alter the frame used by CONT.
// The data pointer, when present, lasts until the next Process launch.
struct process_result {
    enum outcome outcome;
    struct cpu_diagnostics diagnostic;
    uint64_t status; // Only EXITED carries a status.
    bool has_fault_address;
    uintptr_t fault_address;
    unsigned ticks;
    bool resumable;
    bool output_failed, diagnostics_failed; // Sticky per granted destination.
    const struct nvme_report *data;
};

// An occupied slot can be inspected even when its frame is unsafe to resume.
bool process_snapshot(const struct machine *state, struct process_result *out);
bool process_abort(void);
struct process_result process_continue(const struct machine *state);

// The Monitor holds these reservations through suspension. Zero means
// absent. These IDs stay in the kernel. MDLP carries local handles only.
struct program_streams {
    uint64_t input, output, diagnostics;
};

struct process_result process_run(const struct machine *state, const uint8_t *code,
                                  size_t length, unsigned entry, struct program_streams streams);
struct process_result process_test(const struct machine *state, enum fixture test, uintptr_t scratch);
struct process_result process_driver(const struct machine *state, enum nvme_operation mode, uint64_t lba);
