// driver/x86_64/support.c  |  Bind driver operations to Stage 0 x64.
//
// Q35 uses coherent queues and uncached registers. The CPU owns the
// transition out of ring 3. See ../docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "../support.h"

void driver_order(void) { __asm__ volatile("mfence" ::: "memory"); }
void driver_relax(void) { __asm__ volatile("pause"); }

[[noreturn]] void driver_exit(uint64_t status) {
    // The x64 C caller supplies RCX. INT 80h expects the result in RAX.
    __asm__ volatile("int $0x80" :: "a"(status) : "memory");
    __builtin_unreachable();
}
