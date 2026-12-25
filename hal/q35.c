// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
// Trusted QEMU Q35 test disk only. No storage driver, queue or DMA grant.
#include "hal.h"
#include "x86.h"

enum { COMMAND = 4, BUS_MASTER = 4, MEMORY = 2 };

static uint32_t config(uint32_t function, unsigned offset) {
    uint32_t address = 0x80000000 | (function << 8) | offset;
    __asm__ volatile("outl %0,%w1" :: "a"(address), "d"(0xcf8));
    uint32_t value;
    __asm__ volatile("inl %w1,%0" : "=a"(value) : "d"(0xcfc));
    return value;
}

static uint16_t block_master(uint32_t function) {
    uint16_t command = config(function, COMMAND) & ~BUS_MASTER;
    // Write only Command. A dword write could acknowledge PCI status bits.
    __asm__ volatile("outw %0,%w1" :: "a"(command), "d"(0xcfc));
    uint16_t actual = config(function, COMMAND);
    if (actual & BUS_MASTER) stop("PCI bus mastering");
    return actual;
}

static void retire_nvme(uint32_t fn, struct machine *state) {
    uint32_t bar = config(fn, 0x10);
    uint64_t base = bar & ~15u;
    if ((bar & 7) == 4) base |= (uint64_t)config(fn, 0x14) << 32;
    else if (bar & 7) stop("NVMe BAR type");
    state->nvme_bar = base;
    state->pci_before = config(fn, COMMAND);
    if (!(state->pci_before & MEMORY) || base < RAM_BYTES || (base & (PAGE - 1))
        || base >= (1ULL << 46)) stop("NVMe BAR");
    // Still under OVMF's identity map. In the pinned QEMU model CC.EN 1->0
    // drains namespaces and deletes queues. Never adopt firmware's queues.
    volatile uint32_t *cc = (volatile uint32_t *)(base + 0x14);
    volatile uint32_t *csts = (volatile uint32_t *)(base + 0x1c);
    state->nvme_cc = *cc;
    if (state->nvme_cc == UINT32_MAX) stop("NVMe absent");
    *cc = 0;
    for (unsigned i = 0; i < 1000000; ++i) {
        if (!(*csts & 1)) {
            if (*cc || (*csts & 3)) break;
            state->pci_after = block_master(fn);
            return;
        }
        __asm__ volatile("pause");
    }
    stop("NVMe reset");
}

void contain_devices(struct machine *state) {
    // Single root bus, no bridges or hotplug in the supported fixture.
    if (config(0, 0) != 0x29c08086) stop("expected Q35");
    for (unsigned fn = 0; fn < 256; ++fn) {
        uint32_t id = config(fn, 0);
        if (id == UINT32_MAX) continue;
        uint32_t type = config(fn, 8) >> 8;
        if (type == 0x010802 && id == 0x00101b36 && !state->nvme_bar) {
            retire_nvme(fn, state);
        } else if (fn == 0 || (fn == 0xf8 && id == 0x29188086)
                   || (fn == 0xfa && id == 0x29228086)
                   || (fn == 0xfb && id == 0x29308086)) {
            // No AHCI media or other peripheral on this board.
            block_master(fn);
        } else {
            stop("unsupported PCI device");
        }
    }
    if (!state->nvme_bar) stop("missing NVMe");
}
