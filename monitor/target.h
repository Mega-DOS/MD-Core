// monitor/target.h  |  Bind presentation and program eligibility at link time.
//
// The monitor passes copies to the selected CPU and board. These calls
// emit text only. See docs/program.md and ../hal/docs/user.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "../microkernel/process.h"
#include "../display/surface.h"

// Direct calls keep every reporting path in the checked stack graph.
void text(const char *s);
void number(uint64_t value, unsigned base);
const struct surface *board_screen(const struct machine *state);
uint64_t board_free_pages(const struct machine *state);
void board_status(const struct machine *state);
const struct nvme_identity *board_disk_controller(const struct machine *state);
uint16_t board_disk_requester(const struct machine *state);
void cpu_banner(void);
void cpu_translation_status(const struct machine *state);
void cpu_registers(const struct cpu_diagnostics *parked);
void cpu_result(const struct process_result *event);
void cpu_print_driver_result(const struct process_result *event);

// A port without a user entry ABI must leave enabled false. The native
// PE subsystem and instruction alignment are part of the entry contract.
struct program_target {
    bool enabled;
    uint16_t machine, subsystem;
    uint64_t base;
    uint32_t text_rva, entry_alignment;
};
extern const struct program_target program_target;
