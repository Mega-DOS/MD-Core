// hal/x86_64/capabilities.h  |  Validate x86-64 CPU and translation evidence.
//
// The caller samples the CPU. These checks execute no native instructions.
// See ../docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct cpu_sample {
    uint32_t basic_max, extended_max;
    uint32_t features, extended; // Leaf 1 and 80000001 EDX.
    uint32_t leaf1_ebx, widths; // CLFLUSH field and leaf 80000008 EAX.
    uint64_t cr0, cr3, cr4, efer, pat;
    bool la57;
};

struct cpu_limits {
    unsigned physical_bits, line_bytes;
};

static inline const char *cpu_features(const struct cpu_sample *s, struct cpu_limits *out) {
    if (s->basic_max < 1 || s->extended_max < 0x80000008u)
        return "CPU CPUID leaves unavailable";
    // MSR and APIC cover IA32_APIC_BASE. SSE2 covers MFENCE, SEP
    // covers IA32_SYSENTER_CS, and the extended leaf describes EFER.
    enum {
        MSR = 1u << 5, PAE = 1u << 6, APIC = 1u << 9, SEP = 1u << 11,
        PAT = 1u << 16, CLFSH = 1u << 19, SSE2 = 1u << 26,
        SYSCALL = 1u << 11, NX = 1u << 20, LM = 1u << 29,
        BASIC = MSR | PAE | APIC | SEP | PAT | SSE2,
        EXTENDED = SYSCALL | LM,
    };
    if (!(s->extended & NX)) return "NX unavailable";
    if (!(s->features & CLFSH)) return "CLFLUSH unavailable";
    if ((s->features & BASIC) != BASIC || (s->extended & EXTENDED) != EXTENDED)
        return "CPU features unavailable";

    unsigned physical = s->widths & 0xffu;
    unsigned linear = (s->widths >> 8) & 0xffu;
    if (physical < 32 || physical > 52 || (linear != 48 && linear != 57)
        || (linear == 57 && (s->basic_max < 7 || !s->la57)))
        return "CPU address widths";

    // EBX reports eight-byte units. A nonzero power of two in this
    // field divides each 4 KiB table page into whole cache lines.
    unsigned line = ((s->leaf1_ebx >> 8) & 0xffu) * 8;
    if (!line || (line & (line - 1))) return "CPU cache line size";

    *out = (struct cpu_limits){.physical_bits = physical, .line_bytes = line};
    return NULL;
}

// Compare an entire nonempty range to the CPU limit without adding base
// and bytes. Board and device ranges may impose stricter bounds.
static inline bool cpu_span(unsigned bits, uint64_t base, uint64_t bytes) {
    if (bits < 32 || bits > 52) return false;
    uint64_t limit = 1ULL << bits;
    return bytes && base < limit && bytes <= limit - base;
}

// The caller supplies validated limits and a cache-line-aligned base.
// Counting a partial last line separately avoids overflowing bytes.
static inline size_t flush_count(const struct cpu_limits *limits, size_t bytes) {
    return bytes / limits->line_bytes + (bytes % limits->line_bytes != 0);
}

static inline size_t flush_offset(const struct cpu_limits *limits, size_t line) {
    return line * limits->line_bytes;
}

// The caller has already checked CPUID. Inherited firmware may still
// use global translations and have WP or NXE clear before our CR3 load.
static inline bool cpu_controls(const struct cpu_sample *s, const struct cpu_limits *limits,
                                bool installed) {
    // COFF defaults to signed int for enumerators. Keep bit 31 from
    // sign-extending into the high half of the 64-bit control mask.
    enum : uint32_t {
        CR0_PE = 1u << 0, CR0_WP = 1u << 16, CR0_PG = 1u << 31,
        CR4_PAE = 1u << 5, CR4_PGE = 1u << 7,
        CPUID_PGE = 1u << 13,
        EFER_SCE = 1u << 0, EFER_LME = 1u << 8, EFER_LMA = 1u << 10, EFER_NXE = 1u << 11,
        PAGE_BYTES = 4096, CR3_CACHE = (1u << 3) | (1u << 4),
    };
    // The port uses PAT slot zero for ordinary pages (write-back)
    // and slot three, PCD | PWT, for uncached device registers.
    if ((s->pat & 0xff0000ffULL) != 6) return false;
    const uint64_t long_mode = EFER_LME | EFER_LMA;
    const uint64_t known_efer = long_mode | EFER_SCE | EFER_NXE;
    static_assert((uint64_t)CR0_PG == 0x80000000ULL);
    const uint64_t paged_protected_mode = CR0_PE | CR0_PG;
    // The basic controls end at OSXMMEXCPT. Refuse newer controls
    // such as five-level paging, tagged translations and FSGSBASE.
    const uint64_t legacy_cr4 = (1u << 11) - 1;
    if ((s->cr0 & paged_protected_mode) != paged_protected_mode
        || !(s->cr4 & CR4_PAE) || (s->cr4 & ~legacy_cr4)
        || ((s->cr4 & CR4_PGE) && !(s->features & CPUID_PGE))
        || (s->efer & long_mode) != long_mode || (s->efer & ~known_efer))
        return false;

    // Untagged CR3 holds a 4 KiB top-level table address and only the
    // two cache policy bits in its low field.
    const uint64_t page_offset = PAGE_BYTES - 1;
    if ((s->cr3 & page_offset & ~CR3_CACHE)
        || !cpu_span(limits->physical_bits, s->cr3 & ~page_offset, PAGE_BYTES))
        return false;

    // Require supervisor write protection and execute-disable after
    // the switch. Global translations must no longer survive a CR3 load.
    return !installed || ((s->cr0 & CR0_WP) && (s->efer & EFER_NXE) && !(s->cr4 & CR4_PGE));
}
