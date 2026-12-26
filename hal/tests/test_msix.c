// hal/tests/test_msix.c  |  Exercise MSI-X isolation from PCI snapshots.
//
// The baseline is a QEMU Q35 NVMe function after handoff. The host only
// decodes the numeric snapshot. See ../docs/driver-dma.md for the grant.
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../q35/msix.h"

static const uint32_t baseline[64] = {
    [0x00 / 4] = 0x00101b36, [0x04 / 4] = 0x00100403, [0x08 / 4] = 0x01080202,
    [0x10 / 4] = 0x00000004, [0x14 / 4] = 0x00000008, [0x2c / 4] = 0x11001af4,
    [0x34 / 4] = 0x40, [0x3c / 4] = 0x10a,
    [0x40 / 4] = 0x00408011, [0x44 / 4] = 0x2000, [0x48 / 4] = 0x3000,
    [0x60 / 4] = 0x00030001, [0x64 / 4] = 0x00000008,
    [0x80 / 4] = 0x00926010, [0x84 / 4] = 0x10008020,
    [0x8c / 4] = 0x411, [0x90 / 4] = 0x110000, [0xa4 / 4] = 0x300000
};

static void relocated_msix_uses_the_full_bar_extent(void) {
    uint32_t config[64];
    memcpy(config, baseline, sizeof config);
    config[0x34 / 4] = 0x80;
    config[0x40 / 4] = 0;
    config[0x80 / 4] = 0x0092c010;
    config[0xc0 / 4] = 0x40406011; // Function mask set, MSI-X disabled.
    config[0xc4 / 4] = 0x4808;
    config[0xc8 / 4] = 0x7ff0;
    struct msix_layout layout;
    assert(q35_msix(config, 0x8000, &layout));
    assert(layout.table == 0x4808 && layout.pba == 0x7ff0
           && layout.vectors == 65 && layout.capability == 0xc0);
    // The 65th vector needs a second 8-byte word of pending bits.
    config[0xc8 / 4] = 0x7ff8;
    assert(!q35_msix(config, 0x8000, &layout));
}

static void interrupt_storage_cannot_share_driver_pages(void) {
    uint32_t config[64];
    struct msix_layout layout;
    memcpy(config, baseline, sizeof config);
    config[0x44 / 4] = 0x1ff8; // Table straddles the second granted page.
    assert(!q35_msix(config, 0x4000, &layout));
    config[0x44 / 4] = 0x2000;
    config[0x48 / 4] = 0x1ff8; // The pending bits straddle that page as well.
    assert(!q35_msix(config, 0x4000, &layout));
    config[0x48 / 4] = 0x2408; // Overlaps the 65th table entry.
    assert(!q35_msix(config, 0x4000, &layout));
    config[0x48 / 4] = 0x2410; // Adjacent ranges can share a private page.
    assert(q35_msix(config, 0x4000, &layout));

    config[0x44 / 4] = 0x2002;
    assert(!q35_msix(config, 0x4000, &layout));
    config[0x44 / 4] = 0x2000;
    config[0x48 / 4] = 0x3002; // The PBA points to BAR2 instead of BAR0.
    assert(!q35_msix(config, 0x4000, &layout));
    config[0x48 / 4] = 0x3000;
    config[0x44 / 4] = 0xfffffff8; // The interval crosses the offset limit.
    assert(!q35_msix(config, UINT64_C(0x200000000), &layout));
}

static void ambiguous_capability_lists_are_rejected(void) {
    uint32_t config[64];
    struct msix_layout layout;
    memcpy(config, baseline, sizeof config);
    config[0x60 / 4] = 0x00034001; // The last capability points to the first.
    assert(!q35_msix(config, 0x4000, &layout));
    config[0x60 / 4] = 0x00034101; // Next pointer is not dword-aligned.
    assert(!q35_msix(config, 0x4000, &layout));
    config[0x60 / 4] = 0x000300ff; // Unknown capability length and semantics.
    assert(!q35_msix(config, 0x4000, &layout));

    memcpy(config, baseline, sizeof config);
    config[0x40 / 4] = 0x0040f811; // Pointer to a truncated 12-byte MSI-X capability.
    config[0xf8 / 4] = 0x00400011;
    assert(!q35_msix(config, 0x4000, &layout));

    memcpy(config, baseline, sizeof config);
    config[0x80 / 4] = 0x0092b810;
    config[0xb8 / 4] = 0x00036001; // Overlaps the end of QEMU's PCIe v2 allocation.
    assert(!q35_msix(config, 0x4000, &layout));

    memcpy(config, baseline, sizeof config);
    config[0x60 / 4] = 0x0003c001;
    config[0xc0 / 4] = 0x00400011;
    config[0xc4 / 4] = 0x2000;
    config[0xc8 / 4] = 0x3000;
    assert(!q35_msix(config, 0x4000, &layout));
}

static void unsafe_interrupt_states_are_rejected(void) {
    uint32_t config[64];
    struct msix_layout layout;
    memcpy(config, baseline, sizeof config);
    config[0x04 / 4] = 0x00000403; // Capabilities List status bit clear.
    assert(!q35_msix(config, 0x4000, &layout));
    config[0x04 / 4] = 0x00100003; // INTx Disable command bit clear.
    assert(!q35_msix(config, 0x4000, &layout));
    config[0x04 / 4] = baseline[0x04 / 4];

    config[0x40 / 4] = 0xc0408011; // Masking all vectors leaves MSI-X enabled.
    assert(!q35_msix(config, 0x4000, &layout));
    config[0x40 / 4] = 0x08408011; // Reserved MSI-X Message Control bit.
    assert(!q35_msix(config, 0x4000, &layout));
    config[0x40 / 4] = baseline[0x40 / 4];

    config[0x64 / 4] = 0x108; // PME enabled in the Power Management capability.
    assert(!q35_msix(config, 0x4000, &layout));
    config[0x64 / 4] = baseline[0x64 / 4];

    config[0x60 / 4] = 0x0003c001;
    config[0xc0 / 4] = 0x01810005; // 64-bit and mask-capable, with MSI enabled.
    assert(!q35_msix(config, 0x4000, &layout));
    config[0xc0 / 4] = 0x01800005;
    assert(q35_msix(config, 0x4000, &layout));
}

int main(void) {
    struct msix_layout layout;
    assert(q35_msix(baseline, 0x4000, &layout));
    assert(layout.table == 0x2000 && layout.pba == 0x3000
           && layout.vectors == 65 && layout.capability == 0x40);
    relocated_msix_uses_the_full_bar_extent();
    interrupt_storage_cannot_share_driver_pages();
    ambiguous_capability_lists_are_rejected();
    unsafe_interrupt_states_are_rejected();
    puts("Q35 MSI-X fixtures passed");
}
