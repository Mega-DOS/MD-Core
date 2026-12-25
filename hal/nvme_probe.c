// hal/nvme_probe.c  |  Exercise VT-d with three NVMe Identify commands.
//
// Only this startup check uses the admin queue. There are no I/O queues,
// disk addresses or media commands. Run once on the disposable Q35 guest
// while OVMF's mappings still cover BAR0. See docs/dma.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "dma.h"

static struct dma_pages pages;
enum {
    CAP = 0, INTMS = 0x0c, CC = 0x14, CSTS = 0x1c,
    AQA = 0x24, ASQ = 0x28, ACQ = 0x30, SQ_TAIL = 0x1000, CQ_HEAD = 0x1004
};
#define REG32(offset) (*(volatile uint32_t *)(base + (offset)))
#define REG64(offset) (*(volatile uint64_t *)(base + (offset)))

static bool start_admin(uintptr_t base) {
    // CAP encodes maximum queue size minus one, doorbell spacing
    // (bits 35:32) and minimum page size (51:48). Require room for
    // four entries, adjacent 32-bit doorbells and 4 KiB pages.
    uint64_t cap = REG64(CAP);
    if ((uint16_t)cap < 3 || ((cap >> 32) & 15) || ((cap >> 48) & 15)) return false;
    REG32(INTMS) = UINT32_MAX;
    REG32(AQA) = (3 << 16) | 3; // Four completions and four submissions.
    REG64(ASQ) = (uintptr_t)pages.submit;
    REG64(ACQ) = (uintptr_t)pages.complete;
    if (REG32(AQA) != 0x30003 || REG64(ASQ) != (uintptr_t)pages.submit
        || REG64(ACQ) != (uintptr_t)pages.complete) return false;

    // CC.EN starts the controller. The entry size fields are log2
    // bytes, so 6 means 64-byte commands and 4 means 16-byte replies.
    dma_fence();
    REG32(CC) = (4 << 20) | (6 << 16) | 1;
    for (unsigned i = 0; i < 1000000; ++i) {
        uint32_t status = REG32(CSTS);
        if (status & 2) return false;
        if (status & 1) return vtd_clean();
        __asm__ volatile("pause");
    }
    return false;
}

static bool identify(uintptr_t base, unsigned slot, uintptr_t destination) {
    // Submit only one command at a time. Slots 0, 1 and 2 start zeroed
    // and are never recycled. PRP1 points to the first data page.
    // To the controller it is a device address, checked by VT-d.
    volatile uint32_t *sq = pages.submit + slot * 16;
    volatile uint32_t *cq = pages.complete + slot * 4;
    unsigned id = slot + 1;
    sq[0] = (id << 16) | 6; // Command identifier and Identify opcode.
    sq[6] = (uint32_t)destination;
    sq[7] = destination >> 32;
    sq[10] = 1; // CNS 1 asks about the controller, independent of media.
    dma_fence();
    REG32(SQ_TAIL) = slot + 1; // Doorbell tells NVMe to fetch the entry.

    for (unsigned i = 0; i < 1000000; ++i) {
        uint32_t last = cq[3];
        // The phase bit (16) is one for this first trip around the
        // queue. A matching ID, queue zero and advanced submission head
        // distinguish a real completion from old or unrelated RAM.
        if (last & (1u << 16)) {
            dma_fence();
            if ((uint16_t)last != id || cq[2] != slot + 1 || (REG32(CSTS) & 3) != 1)
                return false;
            REG32(CQ_HEAD) = slot + 1;
            // The model may report success even for blocked writes.
            // Only the first command requires a successful status.
            return slot != 0 || (last >> 17) == 0;
        }
        __asm__ volatile("pause");
    }
    return false;
}

static bool known_controller(void) {
    // Identify Controller starts with a little-endian PCI vendor ID.
    // Bytes 4..23 are the serial padded with spaces on the right.
    const char serial[] = "MD0001              ";
    if (pages.answer[0] != 0x36 || pages.answer[1] != 0x1b) return false;
    for (unsigned i = 0; i < 20; ++i)
        if (pages.answer[i + 4] != serial[i]) return false;
    return true;
}

static bool intact(const volatile uint8_t *page, uint8_t marker) {
    for (unsigned i = 0; i < PAGE; ++i)
        if (page[i] != marker) return false;
    return true;
}

static const char *exercise(uintptr_t base, struct dma_proof *proof) {
    if (!start_admin(base)) return "NVMe admin queues";
    if (!identify(base, 0, proof->answer) || !vtd_clean() || !known_controller())
        return "DMA allowed write";
    for (unsigned i = 0; i < sizeof proof->serial - 1; ++i)
        proof->serial[i] = pages.answer[i + 4];
    proof->serial[sizeof proof->serial - 1] = 0;
    uintptr_t guard = (uintptr_t)pages.guard;
    if (!identify(base, 1, guard) || !vtd_denied(&proof->outside, guard)
        || !intact(pages.guard, 0xa5)) return "DMA outside grant";

    // No request is outstanding. Remove only the answer mapping and
    // wait for invalidation. Keep the page quarantined. A fresh marker
    // makes a second copy of the same identity observable if it leaks.
    if (!vtd_revoke(proof->answer)) return "DMA invalidation";
    for (unsigned i = 0; i < PAGE; ++i) pages.answer[i] = 0x5a;
    if (!identify(base, 2, proof->answer) || !vtd_denied(&proof->revoked, proof->answer)
        || !intact(pages.answer, 0x5a)) return "DMA after revocation";
    return NULL;
}

void prove_dma(struct machine *state) {
    for (unsigned i = 0; i < PAGE; ++i) pages.guard[i] = 0xa5;
    vtd_start(&state->dma, &pages);
    enable_probe_master();
    const char *error = exercise(state->nvme_bar, &state->dma);
    // Even a timeout must take the controller offline before reporting
    // failure. A failed stop itself resets the machine. Never free a page
    // based on the passage of time.
    state->pci_after = stop_nvme(state->nvme_bar);
    if (error) stop(error);
    vtd_retire(&pages);
    if (!intact(pages.answer, 0x5a) || !intact(pages.guard, 0xa5)) stop("DMA late write");
}
