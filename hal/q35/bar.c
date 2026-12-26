// hal/q35/bar.c  |  Validate the complete hardware-decoded NVMe aperture.
//
// The board supplies both halves of BAR0 and its sizing readback with
// decoding disabled. See ../docs/driver-dma.md before using this range.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "bar.h"
#include "board.h"

static bool clear_of_peers(const struct bar_limits *limits, uint64_t base, uint64_t bytes) {
    if (!outside_ecam(limits->ecam, base, bytes)) return false;
    if (limits->video.bytes && base < limits->video.base + limits->video.bytes
        && limits->video.base < base + bytes) return false;
    // VGA BAR2 and the empty SATA controller each occupy a single
    // aligned page. Reject malformed peer ranges before comparing them.
    uint64_t peers[] = {limits->vga_regs, limits->ahci, limits->local, limits->io};
    for (unsigned i = 0; i < sizeof peers / sizeof *peers; ++i)
        if ((peers[i] & (PAGE - 1)) || (peers[i] >= base && peers[i] < base + bytes))
            return false;
    return true;
}

bool q35_apic_pages(struct bar_limits *limits, const struct madt *m) {
    // Both register pages must be distinct, clear of PCI decoders, and
    // outside the HPET, LPC, MSI and flash windows. Only the local
    // controller can occupy the CPU's traditional MSI destination page.
    if (m->local == m->io) return false;
    uint64_t pages[] = {m->local, m->io};
    for (unsigned i = 0; i < 2; ++i) {
        uint64_t base = pages[i];
        if (base < (2ULL << 30) || (base & (PAGE - 1))
            || (base >= 0xfed00000 && base < 0xfed20000)
            || (base >= MSI_START && (i || base != MSI_START))
            || !clear_of_peers(limits, base, PAGE)) return false;
    }
    limits->local = m->local;
    limits->io = m->io;
    return true;
}

bool q35_remapper(uint64_t base, const struct bar_limits *limits, struct span nvme) {
    // This port admits one 4 KiB register page in the upper 32-bit
    // MMIO hole. Exclude the I/O APIC and the HPET and LPC register
    // areas, then the entire MSI and flash area from the local APIC up.
    // A DRHD outside these limits cannot justify even a version read.
    if (base < (2ULL << 30) || base >= MSI_START || (base & (PAGE - 1))
        || (base >= CHIPSET_START && base < 0xfed20000)) return false;
    if (base >= nvme.base && base - nvme.base < nvme.bytes) return false;
    return clear_of_peers(limits, base, PAGE);
}

bool q35_bar(uint64_t raw, uint64_t mask, const struct bar_limits *limits, struct span *bar) {
    uint64_t base = raw & ~15ULL, bytes = -(mask & ~15ULL);
    // Type 10b means a 64-bit BAR. I/O and prefetchable apertures
    // cannot supply these device registers. A contiguous high mask
    // yields a power-of-two length, including any private MSI-X pages.
    if ((raw & 15) != 4 || (mask & 15) != 4 || bytes < 2 * PAGE
        || (bytes & (bytes - 1)) || (base & (bytes - 1))
        || limits->address_bits < 32 || limits->address_bits > 52) return false;
    // The temporary supervisor and user roots share only the first
    // 512 GiB of mappings. A narrower physical bus takes precedence.
    unsigned bits = limits->address_bits < 39 ? limits->address_bits : 39;
    uint64_t end = 1ULL << bits;
    if (base >= end || bytes > end - base) return false;
    // Keep the whole decoder clear of RAM, the process aperture,
    // interrupt controllers through pflash and every active peer BAR.
    if (base < RAM_BYTES || (base < (2ULL << 30) && base + bytes > (1ULL << 30))
        || (base < (1ULL << 32) && base + bytes > CHIPSET_START)
        || !clear_of_peers(limits, base, bytes)) return false;
    *bar = (struct span){base, bytes};
    return true;
}
