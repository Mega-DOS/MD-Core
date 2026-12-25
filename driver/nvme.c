// driver/nvme.c  |  A single polled NVMe transaction in ring 3.
//
// The kernel starts us with a reset Q35 controller, zeroed queue pages
// and a private stack. Only the five DMA pages have device addresses.
// See docs/README.md for the grants and fault experiment.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "nvme.h"

enum {
    BAR = 0x40200000, CAP = 0, INTMS = 0x0c, CC = 0x14, CSTS = 0x1c,
    AQA = 0x24, ASQ = 0x28, ACQ = 0x30, DOORBELLS = 0x1000,
    CPU = 0x40202000, DEVICE = 0x20000000, PAGE = 4096,
    ANSWER = DEVICE + 4 * PAGE, DEPTH = 8,
    ENABLE = (4 << 20) | (6 << 16) | 1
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
    uint64_t cap = REG64(CAP);
    if ((uint16_t)cap < DEPTH - 1 || ((cap >> 32) & 15) || ((cap >> 48) & 15)
        || (REG32(CC) & 1) || (REG32(CSTS) & 3)) return 0;
    REG32(INTMS) = UINT32_MAX;
    REG32(AQA) = ((DEPTH - 1) << 16) | (DEPTH - 1);
    REG64(ASQ) = DEVICE;
    REG64(ACQ) = DEVICE + PAGE;
    fence();
    // CC.EN with log2 entry sizes 6 (64-byte commands) and 4 (16-byte replies).
    REG32(CC) = ENABLE;
    return wait_status(1);
}

static int identify(unsigned slot, unsigned nsid) {
    // Never reuse a queue slot or wrap. Each 64-byte command starts
    // zeroed. PRP1 carries the device address of our single answer page.
    volatile uint32_t *sq = (volatile uint32_t *)CPU + slot * 16;
    volatile uint32_t *cq = (volatile uint32_t *)(CPU + PAGE) + slot * 4;
    unsigned id = slot + 1;
    sq[0] = (id << 16) | 6; // Identify
    sq[1] = nsid;
    sq[6] = ANSWER;
    sq[10] = nsid == 0; // CNS 1 selects controller, 0 selects namespace.
    fence();
    REG32(DOORBELLS) = id; // Publish the new tail only after filling the command.

    for (unsigned i = 0; i < 1000000; ++i) {
        uint32_t last = cq[3];
        // First lap has phase 1. Check success, ID, queue 0 and advanced
        // head before consuming the answer and returning the completion.
        if (last & (1u << 16)) {
            fence();
            if (last != ((1u << 16) | id) || cq[2] != id || (REG32(CSTS) & 3) != 1)
                return 0;
            REG32(DOORBELLS + 4) = id;
            return 1;
        }
        __asm__ volatile("pause");
    }
    return 0;
}

static unsigned run(struct nvme_report *report) {
    if (!start()) return 3;
    if (report->mode == 1) {
        // Deliberately cross into the unmapped page after the report. A successful
        // load is an isolation failure even if it reads zero.
        (void)REG32(0x8000);
        return 4;
    }
    if (!identify(0, 0)) return 5;
    for (unsigned i = 0; i < 20; ++i) report->serial[i] = RESPONSE(uint8_t, 4 + i);
    if (!identify(1, 1)) return 6;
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
    if (!report->blocks || report->mode != 0) return 8;

    REG32(CC) = ENABLE | (1 << 14); // Normal shutdown notification.
    return wait_status(1 | (2 << 2)) ? 0 : 9;
}

// The kernel enters here with the x64 call stack alignment and no
// arguments. INT 80h hands RAX to the kernel and retires this instance.
void nvme_main(void) {
    unsigned result = run((struct nvme_report *)0x40207000);
    __asm__ volatile("int $0x80" :: "a"((uint64_t)result) : "memory");
    __builtin_unreachable();
}
