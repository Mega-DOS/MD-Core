// hal/tests/test_vtd.c  |  Exercise the Q35 legacy remapper register layout.
//
// Start with CAP and ECAP observed by QMP. Alternate positions are host
// fixtures only. See ../docs/dma.md for the hardware proof.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include <assert.h>
#include "../q35/vtd_layout.h"

int main(void) {
    const uint64_t cap = 0x00d2008c222f0606, ext = 0x00f00f4a;
    struct vtd_unit unit = {.base = 0xd1234000};
    assert(q35_vtd_layout(cap, ext, &unit));
    assert(unit.base == 0xd1234000 && unit.iotlb == 0xf8 && unit.fault == 0x220);
    assert(q35_vtd_layout(0x00d2008c302f0606, 0x00f0284a, &unit));
    assert(unit.iotlb == 0x288 && unit.fault == 0x300);

    // Fixed registers, a shared block or a pair beyond the mapped page.
    assert(!q35_vtd_layout(cap, 0x00f0024a, &unit));
    assert(!q35_vtd_layout(cap, 0x00f0224a, &unit));
    assert(!q35_vtd_layout(cap, 0x00f0104a, &unit));
    assert(!q35_vtd_layout(cap, 0x00f1004a, &unit));
    assert(!q35_vtd_layout(0x00d2008c032f0606, ext, &unit));
    assert(!q35_vtd_layout(0x00d2008fff2f0606, ext, &unit));
    assert(unit.iotlb == 0x288 && unit.fault == 0x300);

    // Three-level translation, both drains and one fault slot are
    // mandatory. Reject extra writeback or translation protocols.
    assert(!q35_vtd_layout(cap & ~(1ULL << 9), ext, &unit));
    assert(!q35_vtd_layout(cap & ~(1ULL << 54), ext, &unit));
    assert(!q35_vtd_layout(cap & ~(1ULL << 55), ext, &unit));
    assert(!q35_vtd_layout(cap | (1ULL << 40), ext, &unit));
    assert(!q35_vtd_layout(cap | (1ULL << 4), ext, &unit));
    assert(!q35_vtd_layout(cap & ~(63ULL << 16), ext, &unit));
    assert(!q35_vtd_layout(cap, ext | (1ULL << 43), &unit));
    assert(!q35_vtd_layout(cap, ext | (1ULL << 2), &unit));
    assert(!q35_vtd_layout(cap, ext | 1, &unit));
}
