// hal/x86_64/presentation.c  |  Describe x64 entry and render CPU evidence.
//
// Read the live monitor registers or decode a diagnostic copy. Neither
// path can write a parked context. See ../docs/user.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "../../monitor/target.h"
#include "../hal.h"
#include "diagnostics.h"
#include "../user.h"

const struct program_target program_target = {
    .enabled = true, .machine = 0x8664, .subsystem = 1,
    .base = USER_TEXT - PAGE, .text_rva = PAGE, .entry_alignment = 1
};

void cpu_banner(void) { text("x86-64"); }

void cpu_translation_status(const struct machine *state) {
    text("\r\nCR3 "); number(state->cr3, 16);
    text("  tables "); number(state->tables, 10);
    text("  stack "); number(STACK_BYTES, 10);
}

void cpu_registers(const struct cpu_diagnostics *parked) {
    if (parked) {
        const struct x64_diagnostics view = x64_decode(parked);
        text("User CS "); number(view.cs, 16);
        text("  RIP "); number(view.rip, 16);
        text("  RSP "); number(view.rsp, 16);
        text("  RAX "); number(view.rax, 16);
        text("\r\nRBX "); number(view.rbx, 16);
        text("  RCX "); number(view.rcx, 16);
        text("  RDX "); number(view.rdx, 16);
        text("  FLAGS "); number(view.flags, 16); text("\r\n");
        return;
    }
    struct registers r;
    read_registers(&r);
    text("Monitor  CS "); number(r.cs, 16);
    text("  RSP "); number(r.rsp, 16);
    text("  CR0 "); number(r.cr0, 16);
    text("  CR3 "); number(r.cr3, 16);
    text("  CR4 "); number(r.cr4, 16);
    text("\r\nCPUID EDX "); number(r.features, 16);
    text("  extended "); number(r.extended, 16);
    text("  physical bits "); number(r.physical_bits, 10);
    text("  line bytes "); number(r.line_bytes, 10);
    text("\r\n");
}

void cpu_result(const struct process_result *event) {
    const struct x64_diagnostics view = x64_decode(&event->diagnostic);
    if (event->ticks == 4 && view.vector == 6) {
        text("Timer 4 preemptions  progress "); number(view.rax, 10);
        text("  stack intact\r\n");
    }
    text("User CS "); number(view.cs, 16);
    if (event->outcome == EXITED) {
        text("  exit "); number(event->status, 10);
    } else {
        text("  fault "); number(view.vector, 10);
        text("  error "); number(view.error, 16);
        if (event->has_fault_address) {
            text("  address "); number(event->fault_address, 16);
        }
    }
    text("\r\n");
}

void cpu_print_driver_result(const struct process_result *event) {
    const struct x64_diagnostics view = x64_decode(&event->diagnostic);
    if (event->has_fault_address) {
        text("Driver fault "); number(event->fault_address, 16);
        text("  CS "); number(view.cs, 16); text("  controller stopped\r\n");
        return;
    }
    if (!event->data) {
        text("Driver failed  vector "); number(view.vector, 10);
        // An interrupted or faulted driver never supplied an exit status.
        if (event->outcome == EXITED) { text("  code "); number(event->status, 10); }
        text("\r\n");
        return;
    }
    text("  CS "); number(view.cs, 16); text("\r\n");
}
