// hal/tests/test_apic.c  |  Reconcile APIC addresses and controller evidence.
//
// These host samples cannot deliver a timer tick. See ../docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include <assert.h>
#include "../q35/apic.h"
#include "../q35/bar.h"

int main(void) {
    struct madt m = {.local = 0xda110000, .io = 0xda220000, .cpu_id = 3, .io_id = 2};
    assert(xapic_mode(&m, 3, 0xda110900));
    assert(!xapic_mode(&m, 3, 0xda110d00)); // x2APIC uses MSRs.
    assert(!xapic_mode(&m, 3, 0xda110100)); // disabled
    assert(!xapic_mode(&m, 3, 0xfee00900)); // firmware disagrees
    assert(!xapic_mode(&m, 2, 0xda110900));
    struct bar_limits limits = {.ecam = {0xb0000000, 1ULL << 28}};
    assert(q35_apic_pages(&limits, &m));
    assert(!q35_remapper(m.io, &limits, (struct span){0}));
    struct span bar;
    limits.address_bits = 39;
    assert(!q35_bar(m.local | 4, 0xffffffffffffc004ULL, &limits, &bar));
    m.io = m.local;
    assert(!q35_apic_pages(&limits, &m));
    m.io = 0xb0100000;
    assert(!q35_apic_pages(&limits, &m));
    m.io = 0x200000;
    assert(!q35_apic_pages(&limits, &m));
    m.io = 0xfed00000; // HPET
    assert(!q35_apic_pages(&limits, &m));
    m.io = 0xfec00000;
    m.local = 0xfee00000;
    assert(q35_apic_pages(&limits, &m));
    assert(apic_pins(&m, 3u << 24, 0x50014, 2u << 24, 0x170020) == 24);
    assert(!apic_pins(&m, 0, 0x50014, 2u << 24, 0x170020));
    assert(!apic_pins(&m, 3u << 24, 0x10014, 2u << 24, 0x170020));
    assert(!apic_pins(&m, 3u << 24, 0x50014, 0, 0x170020));
    assert(!apic_pins(&m, 3u << 24, 0x50014, 2u << 24, 0xff0020));
}
