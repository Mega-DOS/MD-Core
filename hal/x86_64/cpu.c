// hal/x86_64/cpu.c  |  Admit one long-mode CPU and verify active translations.
//
// Entered from the kernel stack with interrupts masked. The emergency
// UART already works. See ../docs/README.md#before-using-the-cpu.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "cpu.h"
#include "capabilities.h"
#include "../hal.h"

static struct cpu_limits limits;
static struct cpu_sample sample;
static_assert(PAGE == 4096);

struct leaf { uint32_t a, b, c, d; };

static struct leaf cpuid(uint32_t number) {
    struct leaf result;
    // EAX selects the leaf, ECX the subleaf. Capture all four outputs
    // even if we only want a single field from this instruction.
    __asm__ volatile("cpuid" : "=a"(result.a), "=b"(result.b), "=c"(result.c), "=d"(result.d)
                     : "a"(number), "c"(0));
    return result;
}

static uint64_t msr(uint32_t index) {
    // ECX selects a model-specific register. RDMSR returns its 64 bits
    // split between EDX (high) and EAX (low).
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(index));
    return (uint64_t)high << 32 | low;
}

static bool controls(bool installed) {
    __asm__ volatile("mov %%cr0,%0; mov %%cr3,%1; mov %%cr4,%2"
                     : "=r"(sample.cr0), "=r"(sample.cr3), "=r"(sample.cr4) :: "memory");
    sample.efer = msr(0xc0000080);
    return cpu_controls(&sample, &limits, installed);
}

void cpu_start(void) {
    // CPUID is mandatory in long mode. Never infer a missing leaf
    // from a zero result. Some CPUs repeat the highest supported leaf.
    sample.basic_max = cpuid(0).a;
    sample.extended_max = cpuid(0x80000000).a;
    if (sample.basic_max >= 1) {
        struct leaf features = cpuid(1);
        sample.features = features.d;
        sample.leaf1_ebx = features.b;
    }
    // Structured leaf 7, subleaf zero, ECX bit 16 advertises LA57.
    if (sample.basic_max >= 7) sample.la57 = (cpuid(7).c & (1u << 16)) != 0;
    if (sample.extended_max >= 0x80000001) sample.extended = cpuid(0x80000001).d;
    if (sample.extended_max >= 0x80000008) sample.widths = cpuid(0x80000008).a;
    const char *reason = cpu_features(&sample, &limits);
    if (reason) stop(reason);
    // Only now are PAT, EFER and the APIC base MSR legal to sample.
    // The kernel never rewrites IA32_PAT. Check its slots at takeover.
    sample.pat = msr(0x277);
    if (!controls(false)) stop("inherited translation");
}

void read_registers(struct registers *regs) {
    regs->features = sample.features;
    regs->extended = sample.extended;
    regs->physical_bits = limits.physical_bits;
    regs->line_bytes = limits.line_bytes;
    __asm__ volatile("mov %%cr0,%0; mov %%cr3,%1; mov %%cr4,%2; mov %%rsp,%3; mov %%cs,%4"
                     : "=r"(regs->cr0), "=r"(regs->cr3), "=r"(regs->cr4),
                       "=r"(regs->rsp), "=r"(regs->cs));
}

unsigned cpu_apic_id(uint64_t *base) {
    // Reconcile IA32_APIC_BASE and the initial APIC ID from CPUID.1
    // EBX bits 31–24 with the board's single enabled processor.
    *base = msr(0x1b);
    return sample.leaf1_ebx >> 24;
}

unsigned cpu_physical_bits(void) {
    return limits.physical_bits;
}

bool cpu_addressable(uintptr_t base, size_t bytes) {
    return cpu_span(limits.physical_bits, base, bytes);
}

bool cpu_root_active(uintptr_t root) {
    return controls(true) && sample.cr3 == root;
}

void cpu_flush_lines(const void *table, size_t bytes) {
    // These identity-mapped tables start at a page boundary. CLFLUSH
    // takes a virtual address in each physical line,
    // so stepping from the first byte covers every line exactly once.
    if (!cpu_addressable((uintptr_t)table, bytes) || (uintptr_t)table % limits.line_bytes)
        stop("DMA table span");
    size_t count = flush_count(&limits, bytes);
    for (size_t i = 0; i < count; ++i) {
        const uint8_t *line = (const uint8_t *)table + flush_offset(&limits, i);
        __asm__ volatile("clflush (%0)" :: "r"(line) : "memory");
    }
}
