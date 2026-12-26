// driver/nvme.c  |  Polled identification and bounded reads in user mode.
//
// The kernel starts us with a reset controller, zeroed queue pages
// and a private stack. Only granted DMA pages have device addresses.
// See docs/README.md for the grants and fault experiment.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "nvme.h"
#include "namespace.h"
#include "gpt.h"
#include "support.h"
#include "../hal/nvme_regs.h"

enum {
    BAR = 0x40200000,
    CPU = 0x40202000, DEVICE = 0x20000000, PAGE = 4096,
    ANSWER = DEVICE + 4 * PAGE, DEPTH = 8,
    BLOCK = 512, BLOCKS_PER_PAGE = PAGE / BLOCK
};
static_assert(GPT_MAX_BYTES % PAGE == 0);
// One GPT header, one requested block and a full array fit before wrap.
static_assert(2 + GPT_MAX_BYTES / PAGE < DEPTH);
#define REG32(offset) (*(volatile uint32_t *)(uintptr_t)(BAR + (offset)))
#define REG64(offset) (*(volatile uint64_t *)(uintptr_t)(BAR + (offset)))
#define RESPONSE(type, offset) (*(volatile type *)(uintptr_t)(CPU + 4 * PAGE + (offset)))

static int wait_status(unsigned expected) {
    // Check Ready, Controller Fatal Status and Shutdown Status together.
    // A bounded poll limits the experiment. Only the HAL can fence DMA.
    for (unsigned i = 0; i < 1000000; ++i) {
        unsigned status = REG32(CSTS);
        if (status & 2) break;
        if ((status & 15) == expected) return 1;
        driver_relax();
    }
    return 0;
}

static int start(void) {
    // CAP.MQES counts from zero. Require adjacent 32-bit doorbells,
    // 4 KiB pages and a disabled controller from the HAL.
    if (!nvme_queue_supported(REG64(CAP), DEPTH)
        || (REG32(CC) & 1) || (REG32(CSTS) & 3)) return 0;
    REG32(INTMS) = UINT32_MAX;
    REG32(AQA) = nvme_admin_size(DEPTH);
    REG64(ASQ) = DEVICE;
    REG64(ACQ) = DEVICE + PAGE;
    driver_order();
    // CC.EN with log2 entry sizes 6 (64-byte commands) and 4 (16-byte replies).
    REG32(CC) = ENABLE;
    return wait_status(1);
}

static int submit(unsigned queue, unsigned slot, unsigned opcode, unsigned nsid,
                  unsigned prp, unsigned word10, unsigned word11, unsigned word12) {
    // Never reuse a queue slot or wrap. Each 64-byte command starts
    // zeroed. PRP1 carries the device address of our single answer page.
    uintptr_t base = CPU + queue * 2 * PAGE;
    unsigned tail = DOORBELLS + queue * 8;
    volatile uint32_t *sq = (volatile uint32_t *)base + slot * 16;
    volatile uint32_t *cq = (volatile uint32_t *)(base + PAGE) + slot * 4;
    unsigned id = slot + 1;
    sq[0] = (id << 16) | opcode;
    sq[1] = nsid;
    sq[6] = prp;
    sq[10] = word10;
    sq[11] = word11;
    sq[12] = word12;
    driver_order();
    REG32(tail) = id; // Publish the new tail only after filling the command.

    for (unsigned i = 0; i < 1000000; ++i) {
        uint32_t last = cq[3];
        // First lap has phase 1. Check success, ID, queue ID and advanced
        // head before consuming the answer and returning the completion.
        if (last & (1u << 16)) {
            driver_order();
            if (last != ((1u << 16) | id) || cq[2] != ((queue << 16) | id) || (REG32(CSTS) & 3) != 1)
                return 0;
            REG32(tail + 4) = id;
            return 1;
        }
        driver_relax();
    }
    return 0;
}

static void copy_answer(uint8_t *destination, unsigned offset, unsigned bytes) {
    for (unsigned i = 0; i < bytes; ++i) destination[i] = RESPONSE(uint8_t, offset + i);
}

static int read_blocks(unsigned nsid, unsigned slot, uint64_t lba, unsigned blocks,
                       uint8_t *destination) {
    // Words 10 and 11 hold the starting LBA, low half first. The count in
    // word 12 starts at zero. Each transfer fits in the same one-page PRP.
    if (!submit(1, slot, 2, nsid, ANSWER, (uint32_t)lba, lba >> 32, blocks - 1)) return 0;
    copy_answer(destination, 0, blocks * BLOCK);
    return 1;
}

static unsigned read_disk(struct nvme_report *report) {
    if (report->lba >= report->blocks) return 2;
    // Set Features 7 requests one queue pair (both counts start at zero).
    // Create completion queue 1 before the submission queue that uses it.
    // Both queues are physically contiguous (bit 0). Interrupts stay off.
    unsigned sizes = ((DEPTH - 1) << 16) | 1;
    if (!submit(0, 3, 9, 0, 0, 7, 0, 0)) return 10;
    if (!submit(0, 4, 5, 0, DEVICE + 3 * PAGE, sizes, 1, 0)) return 11;
    if (!submit(0, 5, 1, 0, DEVICE + 2 * PAGE, sizes, (1 << 16) | 1, 0)) return 12;

    unsigned nsid = report->nsid;
    if (!read_blocks(nsid, 0, 1, 1, report->header)) return 13;
    uint64_t table_lba;
    uint32_t array_bytes;
    if (!gpt_array(report->header, report->blocks, &table_lba, &array_bytes)) return 14;

    // The validated array is 16 KiB. Copy one DMA page at a time into the
    // private report. The monitor verifies both GPT CRCs before use.
    unsigned slot = 1;
    for (unsigned offset = 0; offset < array_bytes; offset += PAGE) {
        if (!read_blocks(nsid, slot++, table_lba + offset / BLOCK, BLOCKS_PER_PAGE,
                         report->entries + offset)) return 14;
    }
    if (!read_blocks(nsid, slot, report->lba, 1, report->data)) return 15;
    report->entries_bytes = array_bytes;
    return 0;
}

static unsigned run(struct nvme_report *report) {
    if (!start()) return 3;
    // Identify Controller (CNS 1) returns identity before reuse of the answer.
    if (!submit(0, 0, 6, 0, ANSWER, 1, 0, 0)) return 5;
    copy_answer((uint8_t *)&report->controller, 0, sizeof report->controller);

    // Active Namespace IDs (CNS 2) lists IDs greater than the supplied one.
    // The firmware-selected ID must be the first result when starting just
    // below it. Identify Namespace (CNS 0) then supplies its own geometry.
    unsigned nsid = report->nsid;
    if (!nsid || nsid == UINT32_MAX
        || !submit(0, 1, 6, nsid - 1, ANSWER, 2, 0, 0) || RESPONSE(uint32_t, 0) != nsid
        || !submit(0, 2, 6, nsid, ANSWER, 0, 0, 0)) return 6;
    uint64_t blocks = nvme_namespace_blocks((const volatile uint8_t *)(uintptr_t)(CPU + 4 * PAGE));
    if (!blocks) return 7;
    report->block_bytes = BLOCK;
    report->blocks = blocks;
    copy_answer(report->eui, 120, sizeof report->eui);
    if (report->blocks < 3 || report->mode > NVME_READ_BLOCK) return 8;
    if (report->mode == NVME_FAULT_PROBE) {
        // Give QMP a bounded sampling window in this fault fixture only.
        // Then try to read the I/O submission page. Identification has
        // no use for it. Even a successful load of zero is a test failure.
        for (unsigned i = 0; i < 250000; ++i) driver_relax();
        (void)REG32(0x4000);
        return 4;
    }
    unsigned result = report->mode == NVME_READ_BLOCK ? read_disk(report) : 0;

    REG32(CC) = ENABLE | (1 << 14); // Normal shutdown notification.
    return wait_status(1 | (2 << 2)) ? result : 9;
}

// Only the built-in driver gets this private request page. The selected
// user support passes the completion status to its native exit gate.
void nvme_main(void) {
    driver_exit(run((struct nvme_report *)0x40207000));
}
