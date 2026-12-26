// hal/tests/test_capabilities.c  |  Check x86-64 CPU and translation evidence.
//
// Synthetic register snapshots never execute privileged instructions.
// See ../docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include <assert.h>
#include <string.h>
#include "../x86_64/capabilities.h"

static struct cpu_sample supported(void) {
    return (struct cpu_sample){
        .basic_max = 1,
        .extended_max = 0x80000008,
        .features = (1u << 5) | (1u << 6) | (1u << 9) | (1u << 11)
            | (1u << 13) | (1u << 16) | (1u << 19) | (1u << 26),
        .extended = (1u << 11) | (1u << 20) | (1u << 29),
        .leaf1_ebx = 8u << 8,
        .widths = 0x3020, // 48 linear bits, 32 physical bits.
        .cr0 = 0x80000001,
        .cr3 = 0xfffff018, // Final 4 KiB frame below 4 GiB, PCD and PWT set.
        .cr4 = 0xa0, // PAE and inherited PGE.
        .pat = 0x0007040600070406ULL,
        .efer = 0x500, // LME and LMA.
    };
}

static void derive_limits_from_cpuid(void) {
    struct cpu_sample cpu = supported();
    struct cpu_limits limits;
    assert(!cpu_features(&cpu, &limits));
    assert(limits.physical_bits == 32);
    assert(limits.line_bytes == 64);
}

static void missing_cpuid_leaves_stop_discovery(void) {
    struct cpu_sample cpu = supported();
    struct cpu_limits limits = {0};
    cpu.basic_max = 0;
    assert(cpu_features(&cpu, &limits));
    cpu = supported();
    cpu.extended_max = 0x80000000;
    assert(cpu_features(&cpu, &limits));
    cpu.extended_max = 0x80000007;
    assert(cpu_features(&cpu, &limits));
    assert(!limits.physical_bits && !limits.line_bytes);
}

static void missing_features_stop_discovery(void) {
    static const unsigned required_basic[] = {5, 6, 9, 11, 16, 19, 26};
    static const unsigned required_extended[] = {11, 20, 29};
    struct cpu_limits limits;
    for (unsigned i = 0; i < sizeof required_basic / sizeof *required_basic; ++i) {
        struct cpu_sample cpu = supported();
        cpu.features &= ~(1u << required_basic[i]);
        const char *reason = cpu_features(&cpu, &limits);
        assert(reason);
        if (required_basic[i] == 19) assert(!strcmp(reason, "CLFLUSH unavailable"));
    }
    for (unsigned i = 0; i < sizeof required_extended / sizeof *required_extended; ++i) {
        struct cpu_sample cpu = supported();
        cpu.extended &= ~(1u << required_extended[i]);
        const char *reason = cpu_features(&cpu, &limits);
        assert(reason);
        if (required_extended[i] == 20) assert(!strcmp(reason, "NX unavailable"));
    }
}

static void inconsistent_cpuid_limits_stop_discovery(void) {
    static const uint32_t invalid_widths[] = {0, 0x301f, 0x3035, 0x2f20, 0x3120, 0x3a20};
    struct cpu_limits limits;
    for (unsigned i = 0; i < sizeof invalid_widths / sizeof *invalid_widths; ++i) {
        struct cpu_sample cpu = supported();
        cpu.widths = invalid_widths[i];
        assert(cpu_features(&cpu, &limits));
    }
    struct cpu_sample cpu = supported();
    cpu.leaf1_ebx = 0;
    assert(cpu_features(&cpu, &limits));
    cpu.leaf1_ebx = 3u << 8; // 24 bytes cannot tile a 4 KiB CPU page.
    assert(cpu_features(&cpu, &limits));
    cpu.basic_max = 7;
    cpu.la57 = true;
    cpu.widths = 0x3934; // A 57-bit capability does not imply active 5-level paging.
    cpu.leaf1_ebx = 16u << 8;
    assert(!cpu_features(&cpu, &limits));
    assert(limits.physical_bits == 52 && limits.line_bytes == 128);
}

static void physical_spans_must_fit_the_reported_width(void) {
    assert(cpu_span(32, 0xfffff000, 4096));
    assert(!cpu_span(32, 0xfffff000, 4097));
    assert(!cpu_span(32, 0x100000000, 1));
    assert(cpu_span(52, 0xfffffffffffff, 1));
    assert(!cpu_span(52, 0xfffffffffffff, 2));
    assert(!cpu_span(52, 1, UINT64_MAX));
    assert(!cpu_span(52, UINT64_MAX, 2));
    assert(!cpu_span(52, 0, 0));
    assert(!cpu_span(31, 0, 1));
    assert(!cpu_span(64, 0, 1));
}

static void cache_flushes_cover_the_last_partial_line(void) {
    struct cpu_sample cpu = supported();
    struct cpu_limits limits;
    cpu.leaf1_ebx = 4u << 8;
    assert(!cpu_features(&cpu, &limits));
    assert(flush_count(&limits, 0) == 0);
    assert(flush_count(&limits, 32) == 1);
    assert(flush_count(&limits, 33) == 2);
    assert(flush_count(&limits, 4096) == 128);
    for (unsigned i = 0; i < 128; ++i) assert(flush_offset(&limits, i) == i * 32);
    cpu.leaf1_ebx = 16u << 8;
    assert(!cpu_features(&cpu, &limits));
    assert(flush_count(&limits, 65) == 1);
    assert(flush_count(&limits, 129) == 2);
    for (unsigned i = 0; i < 32; ++i) assert(flush_offset(&limits, i) == i * 128);
    assert(flush_count(&limits, SIZE_MAX) == SIZE_MAX / 128 + 1);
}

static void inherited_controls_require_four_level_long_mode(void) {
    static const unsigned unsupported_cr4[] = {12, 16, 17, 20, 21, 22, 23, 24, 28};
    struct cpu_sample cpu = supported();
    struct cpu_limits limits;
    cpu.basic_max = 7;
    cpu.la57 = true;
    cpu.widths = 0x3920; // Five-level capability with four active levels.
    assert(!cpu_features(&cpu, &limits));
    assert(cpu_controls(&cpu, &limits, false));
    for (unsigned i = 0; i < sizeof unsupported_cr4 / sizeof *unsupported_cr4; ++i) {
        struct cpu_sample incompatible = cpu;
        incompatible.cr4 |= 1ULL << unsupported_cr4[i];
        assert(!cpu_controls(&incompatible, &limits, false));
    }

    const struct cpu_sample compatible = cpu;
    cpu.pat |= 6ULL << 24; // MMIO would select write-back.
    assert(!cpu_controls(&cpu, &limits, false));
    cpu = compatible;
    cpu.la57 = false;
    assert(cpu_features(&cpu, &limits));
    cpu = compatible;
    assert(!cpu_features(&cpu, &limits));
    cpu.cr0 &= ~1ULL;
    assert(!cpu_controls(&cpu, &limits, false));
    cpu = compatible;
    cpu.cr0 &= ~(1ULL << 31);
    assert(!cpu_controls(&cpu, &limits, false));
    cpu = compatible;
    cpu.cr4 &= ~(1ULL << 5);
    assert(!cpu_controls(&cpu, &limits, false));
    cpu = compatible;
    cpu.efer &= ~(1ULL << 8);
    assert(!cpu_controls(&cpu, &limits, false));
    cpu = compatible;
    cpu.efer &= ~(1ULL << 10);
    assert(!cpu_controls(&cpu, &limits, false));
    cpu = compatible;
    cpu.features &= ~(1u << 13);
    assert(!cpu_controls(&cpu, &limits, false));
    cpu = compatible;
    cpu.cr3 |= 1;
    assert(!cpu_controls(&cpu, &limits, false));
    cpu.cr3 = 0x100000000;
    assert(!cpu_controls(&cpu, &limits, false));
    cpu.cr3 = 1ULL << 63;
    assert(!cpu_controls(&cpu, &limits, false));
}

static void installed_controls_protect_pages_and_retire_translations(void) {
    struct cpu_sample cpu = supported();
    struct cpu_limits limits;
    assert(!cpu_features(&cpu, &limits));
    assert(!cpu_controls(&cpu, &limits, true));

    cpu.cr0 |= (1ULL << 16) | (1ULL << 3); // WP and TS after entering a user process.
    cpu.efer |= 1ULL << 11;
    cpu.cr4 &= ~(1ULL << 7);
    assert(cpu_controls(&cpu, &limits, true));

    struct cpu_sample unsafe = cpu;
    unsafe.cr0 &= ~(1ULL << 16);
    assert(!cpu_controls(&unsafe, &limits, true));
    unsafe = cpu;
    unsafe.efer &= ~(1ULL << 11);
    assert(!cpu_controls(&unsafe, &limits, true));
    unsafe = cpu;
    unsafe.cr4 |= 1ULL << 7;
    assert(!cpu_controls(&unsafe, &limits, true));
}

int main(void) {
    derive_limits_from_cpuid();
    missing_cpuid_leaves_stop_discovery();
    missing_features_stop_discovery();
    inconsistent_cpuid_limits_stop_discovery();
    physical_spans_must_fit_the_reported_width();
    cache_flushes_cover_the_last_partial_line();
    inherited_controls_require_four_level_long_mode();
    installed_controls_protect_pages_and_retire_translations();
}
