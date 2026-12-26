// hal/vtd.c  |  Give one Q35 requester directional DMA mappings.
//
// This is the pinned QEMU Intel IOMMU in legacy mode, with a single
// fault slot and register invalidation. No device-side
// translation caches or queued invalidation. See docs/dma.md and docs/driver-dma.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "dma.h"
#include "cpu.h"

// The caller identity maps the chipset window. These
// volatile loads and stores access hardware, not firmware services.
enum {
    VERSION = 0, CAP = 8, ECAP = 0x10, COMMAND = 0x18, STATUS = 0x1c,
    ROOT = 0x20, CONTEXT = 0x28, FAULTS = 0x34, FAULT_CONTROL = 0x38,
    READ = 1, WRITE = 2, BOTH = READ | WRITE
};
static const uint32_t SET_ROOT = 1u << 30, TRANSLATE = 1u << 31;
#define REG32(offset) (*(volatile uint32_t *)(unit->base + (offset)))
#define REG64(offset) (*(volatile uint64_t *)(unit->base + (offset)))

// Static zeroes deny everything by default. Root and context entries
// use two 64-bit words each. The three levels below them use one each.
alignas(PAGE) static uint64_t root[512], context[512], top[512], directory[512];
alignas(PAGE) static uint64_t leaves[2][512];

static uint64_t *leaf(uintptr_t address) {
    // The four consecutive pages can straddle a 2 MiB boundary. Give
    // adjacent spans different tables. All 128 MiB fit under top[0].
    unsigned span = address >> 21;
    return &leaves[span & 1][(address >> 12) & 511];
}

static void grant(uintptr_t address, unsigned rights) {
    unsigned span = address >> 21;
    directory[span] = (uintptr_t)leaves[span & 1] | BOTH;
    *leaf(address) = address | rights;
}

static bool acknowledged(const struct vtd_unit *unit, uint32_t status) {
    for (unsigned i = 0; i < 1000000; ++i) {
        if (REG32(STATUS) == status) return true;
        cpu_pause();
    }
    return false;
}

// Bit 63 starts each command and clears on completion. The reported
// scope must be global (01). A cleared busy bit alone can mean failure.
static bool invalidate(const struct vtd_unit *unit, unsigned reg, uint64_t request, unsigned scope) {
    const uint64_t busy = 1ULL << 63;
    REG64(reg) = busy | request;
    for (unsigned i = 0; i < 1000000; ++i) {
        uint64_t result = REG64(reg);
        if (!(result & busy)) return ((result >> scope) & 3) == 1;
        cpu_pause();
    }
    return false;
}

static void publish(const uint64_t *table) {
    // This QEMU unit doesn't advertise coherent page walks. Write
    // each full table back before fencing the batch and invalidating.
    cpu_flush_lines(table, PAGE);
}

static bool flush(const struct vtd_unit *unit, bool contexts) {
    publish(root);
    publish(context);
    publish(top);
    publish(directory);
    publish(leaves[0]);
    publish(leaves[1]);
    dma_fence();
    // First forget requester-to-domain bindings if they changed. Then
    // flush cached page translations. Bits 49 and 48 request draining
    // earlier reads and writes. Only the pinned model is supported.
    if (contexts && !invalidate(unit, CONTEXT, 1ULL << 61, 59)) return false;
    return invalidate(unit, unit->iotlb, (1ULL << 60) | (3ULL << 48), 57);
}

bool vtd_clean(const struct vtd_unit *unit) {
    return REG32(STATUS) == (SET_ROOT | TRANSLATE) && REG64(ROOT) == (uintptr_t)root
        && !REG32(FAULTS) && !(REG64(unit->fault + 8) >> 63);
}

void vtd_start(struct dma_proof *proof, const struct dma_pages *pages) {
    struct vtd_unit *unit = &proof->unit;
    if (REG32(VERSION) != 0x10) stop("VT-d missing or unsupported");
    if (!q35_vtd_layout(REG64(CAP), REG64(ECAP), unit)) stop("VT-d capabilities");
    // No inherited root, translation, queued invalidations, interrupt
    // remapping, commands in flight or pending faults. Require masked
    // fault delivery. Only now are the two computed blocks safe to read.
    if (REG32(STATUS) || REG64(ROOT) || REG64(CONTEXT) >> 63 || REG64(unit->iotlb) >> 63
        || REG32(FAULTS) || REG64(unit->fault + 8) >> 63
        || REG32(FAULT_CONTROL) != (1u << 31)) stop("VT-d inherited state");

    // Only bus 0 has a context table. Only the matched endpoint is present.
    // Context high word: domain 1 in bits 23:8, address width code 1
    // for three levels. No pass-through, no fault suppression.
    uint8_t requester = proof->requester;
    proof->root = (uintptr_t)root;
    proof->answer = (uintptr_t)pages->answer;
    root[0] = (uintptr_t)context | 1;
    context[2 * requester] = (uintptr_t)top | 1;
    context[2 * requester + 1] = (1 << 8) | 1;
    top[0] = (uintptr_t)directory | BOTH;
    grant((uintptr_t)pages->submit, READ);
    grant((uintptr_t)pages->complete, WRITE);
    grant(proof->answer, WRITE);

    publish(root);
    dma_fence();
    REG64(ROOT) = proof->root;
    REG32(COMMAND) = SET_ROOT;
    if (!acknowledged(unit, SET_ROOT) || !flush(unit, true)) stop("VT-d root or invalidation");
    REG32(COMMAND) = TRANSLATE;
    if (!acknowledged(unit, SET_ROOT | TRANSLATE) || !vtd_clean(unit)) stop("VT-d enable");
}

bool vtd_denied(const struct dma_proof *proof, struct dma_fault *fault, uintptr_t address) {
    const struct vtd_unit *unit = &proof->unit;
    // Exactly one pending fault, no overflow. No other device is active.
    // The NVMe completion orders the data attempt before this inspection.
    if (REG32(FAULTS) != 2) return false;
    fault->info = REG64(unit->fault + 8);
    fault->address = REG64(unit->fault);
    // High word: valid (63), write (62 clear), reason 05 (39:32),
    // no process address space ID (31 clear), requester (15:0).
    // The low word contains the offending page.
    uint64_t info = fault->info;
    if (fault->address != address || (info >> 62) != 2
        || (uint8_t)(info >> 32) != 5 || (info & (1u << 31)) || (uint16_t)info != proof->requester) return false;
    REG64(unit->fault + 8) = 1ULL << 63; // Write one to clear before the next attempt.
    return vtd_clean(unit);
}

bool vtd_revoke(const struct dma_proof *proof) {
    const struct vtd_unit *unit = &proof->unit;
    *leaf(proof->answer) = 0;
    return flush(unit, false) && vtd_clean(unit);
}

void vtd_retire(const struct dma_pages *pages, const struct dma_proof *proof) {
    const struct vtd_unit *unit = &proof->unit;
    uint8_t requester = proof->requester;
    // Controller stopped and bus mastering off. Retire the two remaining
    // grants and detach the requester. Leave translation ON, with an empty
    // root, before allowing any of the pages to change owners.
    *leaf((uintptr_t)pages->submit) = 0;
    *leaf((uintptr_t)pages->complete) = 0;
    context[2 * requester] = 0;
    root[0] = 0;
    if (!flush(unit, true) || !vtd_clean(unit)) stop("VT-d retirement");
}

// Five private pages in the retained, identity-mapped image. A separate
// last-level table keeps the startup proof's identity grants unreachable.
// IOVA 0x20000000 selects top[0], directory[256], then slots 0..4.
alignas(PAGE) static volatile uint64_t buffers[5][PAGE / 8];
alignas(PAGE) static uint64_t driver_table[512];
enum { DRIVER_BASE = 0x20000000, DRIVER_SLOT = DRIVER_BASE >> 21 };

static bool empty_root(void) {
    for (unsigned i = 0; i < 512; ++i)
        if (root[i]) return false;
    return true;
}

static void clear_buffers(void) {
    for (unsigned i = 0; i < 5; ++i)
        for (unsigned j = 0; j < PAGE / 8; ++j) buffers[i][j] = 0;
    dma_fence();
}

void driver_grant(uintptr_t frames[5], bool io, const struct dma_proof *proof) {
    const struct vtd_unit *unit = &proof->unit;
    uint8_t requester = proof->requester;
    if (!vtd_clean(unit) || !empty_root()) stop("VT-d inherited binding");
    // Retire any startup directory pointers while the empty root blocks
    // all walks. Identify needs only admin queues and a result page.
    // Leave the I/O slots empty in both views unless READ needs them.
    clear_buffers();
    for (unsigned i = 0; i < 512; ++i) directory[i] = 0;
    for (unsigned i = 0; i < 5; ++i) {
        if (!io && (i == 2 || i == 3)) {
            frames[i] = driver_table[i] = 0;
            continue;
        }
        frames[i] = (uintptr_t)buffers[i];
        driver_table[i] = frames[i] | (i == 0 || i == 2 ? READ : WRITE);
    }
    directory[DRIVER_SLOT] = (uintptr_t)driver_table | BOTH;
    context[2 * requester] = (uintptr_t)top | 1;
    publish(driver_table);
    dma_fence();
    root[0] = (uintptr_t)context | 1;
    if (!flush(unit, true) || !vtd_clean(unit)) stop("VT-d driver activation");
}

void driver_revoke(const struct dma_proof *proof) {
    const struct vtd_unit *unit = &proof->unit;
    uint8_t requester = proof->requester;
    root[0] = 0;
    context[2 * requester] = 0;
    directory[DRIVER_SLOT] = 0;
    for (unsigned i = 0; i < 5; ++i) driver_table[i] = 0;
    publish(driver_table);
    if (!flush(unit, true) || !vtd_clean(unit) || !empty_root())
        stop("NVMe driver retirement");
    clear_buffers();
}
