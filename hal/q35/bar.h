// hal/q35/bar.h  |  Describe the windows that bound a Q35 NVMe BAR.
//
// Addresses and lengths are bytes. Zero peer windows mean no decoder.
// See ../docs/driver-dma.md for the supported topology.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "discovery.h"

struct bar_limits {
    unsigned address_bits;
    struct span ecam, video;
    uint64_t vga_regs, ahci, local, io;
};

bool q35_apic_pages(struct bar_limits *limits, const struct madt *m);
bool q35_bar(uint64_t raw, uint64_t mask, const struct bar_limits *limits, struct span *bar);
bool q35_remapper(uint64_t base, const struct bar_limits *limits, struct span nvme);
