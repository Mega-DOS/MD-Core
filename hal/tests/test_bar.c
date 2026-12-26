// hal/tests/test_bar.c  |  Check the Q35 polled NVMe register contract.
//
// Use the observed QEMU capability and alternate firmware placements.
// These are host checks only. See ../docs/driver-dma.md for live evidence.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include <assert.h>
#include "../nvme_regs.h"
#include "../q35/bar.h"

int main(void) {
    struct bar_limits limits = {.address_bits = 39, .ecam = {0xb0000000, 1ULL << 28},
                                .video = {0xc0000000, 1ULL << 24},
                                .vga_regs = 0xc1001000, .ahci = 0xc1000000};
    const uint64_t mask = 0xffffffffffffc004ULL;
    struct span bar;
    // The controller can share a 1 GiB directory with VGA, at a nonzero index.
    assert(q35_bar(0xc1014004, mask, &limits, &bar));
    assert(bar.base == 0xc1014000 && bar.bytes == 16384);
    assert(q35_bar(0x820008004, mask, &limits, &bar));
    assert(bar.base == 0x820008000ULL && bar.bytes == 16384);

    // Reject nonmemory, 32-bit and prefetchable forms, a non-contiguous
    // size mask or alignment, address wrap and any unrepresentable end.
    assert(!q35_bar(0xc1014001, mask, &limits, &bar));
    assert(!q35_bar(0xc1014000, mask, &limits, &bar));
    assert(!q35_bar(0xc101400c, mask, &limits, &bar));
    assert(!q35_bar(0xc1014004, mask & ~(1ULL << 19), &limits, &bar));
    assert(!q35_bar(0xc1015004, mask, &limits, &bar));
    assert(!q35_bar(0xffffffffffffc004ULL, mask, &limits, &bar));
    assert(!q35_bar(0x8000000004ULL, mask, &limits, &bar));
    limits.address_bits = 35;
    assert(!q35_bar(0x800000004, mask, &limits, &bar));
    limits.address_bits = 39;
    // RAM, process address space, ECAM, VGA, AHCI, chipset registers.
    const uint64_t conflicts[] = {0x4000, 0x40000000, 0xb0000000, 0xc0000000,
                                  0xc1000000, 0xfed90000, 0xffc00000};
    for (unsigned i = 0; i < sizeof conflicts / sizeof *conflicts; ++i)
        assert(!q35_bar(conflicts[i] | 4, mask, &limits, &bar));
    limits.ahci = 0;
    assert(!q35_bar(0xc1000004, mask, &limits, &bar)); // BAR2 on the second page.
    assert(q35_bar(0xc1020004, 0xfffffffffffe0004ULL, &limits, &bar));
    assert(bar.bytes == 128 * 1024);
    const uint64_t cap = 0x4008200f0107ff;
    assert(nvme_queue_supported(cap, 8));
    assert(!nvme_queue_supported(cap | (1ULL << 56), 8)); // Persistent memory region.
    assert(!nvme_queue_supported(cap | (1ULL << 57), 8)); // Controller memory buffer.
    assert(!nvme_queue_supported(cap & ~(1ULL << 37), 8)); // No NVM command set.
    assert(!nvme_queue_supported(cap | (1ULL << 48), 8));
    assert(!nvme_queue_supported(cap | (1ULL << 32), 8));
    assert(!nvme_queue_supported(cap | (15ULL << 32), 8));
    assert(!nvme_queue_supported((cap & ~0xffffULL) | 6, 8));
}
