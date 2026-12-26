// hal/q35/vtd_layout.c  |  Validate a legacy Intel VT-d register layout.
//
// Pure capability decoding for the Q35 board. Caller checks version 1.0
// first and retains the result through GO. See ../docs/dma.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "vtd_layout.h"

static bool register_block(unsigned offset) {
    // Each aligned block must fit wholly in the first MMIO page.
    // Keep clear of the fixed command, interrupt and queue registers
    // through EFh and the memory-type register area at 100h..1FFh.
    return offset >= 0xf0 && offset <= 4096 - 16 && (offset < 0x100 || offset >= 0x200);
}

bool q35_vtd_layout(uint64_t cap, uint64_t ext, struct vtd_unit *unit) {
    // FRO and IRO count 16-byte blocks. The IOTLB command follows
    // an 8-byte invalidation address. A fault occupies the whole block.
    unsigned fault = ((cap >> 24) & 1023) * 16;
    unsigned iotlb_block = ((ext >> 8) & 1023) * 16;
    // SAGAW bit 1 selects three levels. MGAW is encoded as width
    // minus one. Require both drains, one fault record and no advanced
    // fault log, write-buffer flush, protected region or caching mode.
    unsigned width = ((cap >> 16) & 63) + 1;
    if (!(cap & (1 << 9)) || width < 39 || width > 52 || (cap & 0xf8)
        || ((cap >> 54) & 3) != 3 || ((cap >> 40) & 255)) return false;
    // Allow advertised queued invalidation, interrupt remapping and
    // pass-through (bits 1, 3, 6), never enable them. Only IRO and the
    // interrupt handle mask may otherwise vary. This admits the tested
    // noncoherent walks only, without device TLBs, PASID or scalable mode.
    const uint64_t supported = (15ULL << 20) | (1023ULL << 8) | 0x4a;
    if (ext & ~supported) return false;
    if (!register_block(fault) || !register_block(iotlb_block) || fault == iotlb_block) return false;
    unit->iotlb = iotlb_block + 8;
    unit->fault = fault;
    return true;
}
