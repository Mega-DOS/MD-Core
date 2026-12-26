// driver/aarch64/support.c  |  Compile the driver for an Arm user ABI probe.
//
// A full-system DMB orders coherent memory and device accesses. It cannot
// clean a cache or create an SMMU mapping. See ../docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "../support.h"

void driver_order(void) { __asm__ volatile("dmb sy" ::: "memory"); }
void driver_relax(void) { __asm__ volatile("yield"); }

[[noreturn]] void driver_exit(uint64_t status) {
    // Compile-only binding. X0 carries the status, X8 selects the proposed
    // exit operation (zero). No Arm user trap handler exists in Stage 0.
    register uint64_t result __asm__("x0") = status;
    __asm__ volatile("mov x8, xzr\n\tsvc #0" :: "r"(result) : "x8", "memory");
    __builtin_unreachable();
}
