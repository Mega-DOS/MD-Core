// driver/nvme.c  |  A single polled NVMe transaction in ring 3.
//
// The kernel starts us with a reset Q35 controller, zeroed queue pages
// and a private stack. Only granted DMA pages have device addresses.
// See docs/README.md for the grants and fault experiment.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "nvme.h"
#include "../hal/nvme_regs.h"

enum {
    BAR = 0x40200000,
    CPU = 0x40202000, DEVICE = 0x20000000, PAGE = 4096,
    ANSWER = DEVICE + 4 * PAGE, DEPTH = 8
};
#define REG32(offset) (*(volatile uint32_t *)(uintptr_t)(BAR + (offset)))
#define REG64(offset) (*(volatile uint64_t *)(uintptr_t)(BAR + (offset)))
#define RESPONSE(type, offset) (*(volatile type *)(uintptr_t)(CPU + 4 * PAGE + (offset)))

static void fence(void) {
    // Order ordinary cached RAM and device register accesses on x86.
    __asm__ volatile("mfence" ::: "memory");
}

static int wait_status(unsigned expected) {
    // Check Ready, Controller Fatal Status and Shutdown Status together.
    // A bounded poll limits the experiment. Only the HAL can fence DMA.
    for (unsigned i = 0; i < 1000000; ++i) {
        unsigned status = REG32(CSTS);
        if (status & 2) break;
        if ((status & 15) == expected) return 1;
        __asm__ volatile("pause");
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
    fence();
    // CC.EN with log2 entry sizes 6 (64-byte commands) and 4 (16-byte replies).
    REG32(CC) = ENABLE;
    return wait_status(1);
}

static int submit(unsigned queue, unsigned slot, unsigned opcode, unsigned nsid,
                  unsigned prp, unsigned word10, unsigned word11) {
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
    fence();
    REG32(tail) = id; // Publish the new tail only after filling the command.

    for (unsigned i = 0; i < 1000000; ++i) {
        uint32_t last = cq[3];
        // First lap has phase 1. Check success, ID, queue ID and advanced
        // head before consuming the answer and returning the completion.
        if (last & (1u << 16)) {
            fence();
            if (last != ((1u << 16) | id) || cq[2] != ((queue << 16) | id) || (REG32(CSTS) & 3) != 1)
                return 0;
            REG32(tail + 4) = id;
            return 1;
        }
        __asm__ volatile("pause");
    }
    return 0;
}

static int read_block(unsigned slot, uint64_t lba, uint8_t *destination) {
    // The two command words hold the starting logical block, low half
    // first. Word 12 remains zero, requesting exactly one block.
    if (!submit(1, slot, 2, 1, ANSWER, (uint32_t)lba, lba >> 32)) return 0;
    for (unsigned i = 0; i < 512; ++i) destination[i] = RESPONSE(uint8_t, i);
    return 1;
}

static unsigned read_disk(struct nvme_report *report) {
    if (report->lba >= report->blocks) return 2;
    // Set Features 7 requests one queue pair (both counts start at zero).
    // Create completion queue 1 before the submission queue that uses it.
    // Both queues are physically contiguous (bit 0). Interrupts stay off.
    unsigned sizes = ((DEPTH - 1) << 16) | 1;
    if (!submit(0, 2, 9, 0, 0, 7, 0)) return 10;
    if (!submit(0, 3, 5, 0, DEVICE + 3 * PAGE, sizes, 1)) return 11;
    if (!submit(0, 4, 1, 0, DEVICE + 2 * PAGE, sizes, (1 << 16) | 1)) return 12;

    if (!read_block(0, 1, report->header)) return 13;
    if (!read_block(1, 2, report->entries)) return 14;
    if (!read_block(2, report->lba, report->data)) return 15;
    return 0;
}

static unsigned run(struct nvme_report *report) {
    if (!start()) return 3;
    // Identify (opcode 6) selects the controller with CNS 1 and namespace 1 with CNS 0.
    if (!submit(0, 0, 6, 0, ANSWER, 1, 0)) return 5;
    for (unsigned i = 0; i < 20; ++i) report->serial[i] = RESPONSE(uint8_t, 4 + i);
    if (!submit(0, 1, 6, 1, ANSWER, 0, 0)) return 6;
    // This fixture has one namespace. FLBAS selects its active format
    // from descriptors starting at byte 128. Require no metadata and
    // a data size of 2^9 bytes. NSZE counts blocks, including LBA zero.
    unsigned format = RESPONSE(uint8_t, 26);
    if (format > 15 || format > RESPONSE(uint8_t, 25)) return 7;
    uint32_t descriptor = RESPONSE(uint32_t, 128 + 4 * format);
    if ((descriptor & 0xffffff) != (9 << 16)) return 7;
    report->block_bytes = 512;
    report->blocks = RESPONSE(uint64_t, 0);
    report->nsid = 1;
    for (unsigned i = 0; i < 8; ++i) report->eui[i] = RESPONSE(uint8_t, 120 + i);
    if (report->blocks < 3 || report->mode > NVME_READ_BLOCK) return 8;
    if (report->mode == NVME_FAULT_PROBE) {
        // Give QMP a bounded sampling window in this fault fixture only.
        // Then try to read the I/O submission page. Identification has
        // no use for it. Even a successful load of zero is a test failure.
        for (unsigned i = 0; i < 250000; ++i) __asm__ volatile("pause");
        (void)REG32(0x4000);
        return 4;
    }
    unsigned result = report->mode == NVME_READ_BLOCK ? read_disk(report) : 0;

    REG32(CC) = ENABLE | (1 << 14); // Normal shutdown notification.
    return wait_status(1 | (2 << 2)) ? result : 9;
}

// The kernel enters here with the x64 call stack alignment and no
// arguments. INT 80h hands RAX to the kernel and retires this instance.
void nvme_main(void) {
    unsigned result = run((struct nvme_report *)0x40207000);
    __asm__ volatile("int $0x80" :: "a"((uint64_t)result) : "memory");
    __builtin_unreachable();
}
