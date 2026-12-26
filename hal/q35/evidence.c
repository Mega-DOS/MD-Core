// hal/q35/evidence.c  |  Present the Q35 evidence saved during startup.
//
// These records outlive the firmware mappings. Do not touch the controller
// or repeat the DMA probe to display them. See ../docs/dma.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "../../monitor/target.h"
#include "../hal.h"

const struct surface *board_screen(const struct machine *state) { return &state->screen; }
uint64_t board_free_pages(const struct machine *state) { return state->memory.free; }
const struct nvme_identity *board_disk_controller(const struct machine *state) {
    return &state->dma.controller;
}
uint16_t board_disk_requester(const struct machine *state) { return state->dma.requester; }

static void denied(const char *label, const struct dma_fault *fault) {
    text(label); number(fault->address, 16);
    text("  fault "); number(fault->info, 16);
    text("  4 KiB intact\r\n");
}

void board_status(const struct machine *state) {
    text("Q35  RAM pages "); number(state->memory.total, 10);
    text("  conventional "); number(state->memory.free, 10);
    text("  image "); number(state->memory.image, 10);
    text("  retained "); number(state->memory.retained, 10);
    cpu_translation_status(state);
    text("  COM1 IRQs "); number(serial_interrupts(), 10);
    text("\r\nPCIe ECAM "); number(state->ecam.base, 16);
    text("  bytes "); number(state->ecam.bytes, 16);
    if (state->screen.pixels) {
        text("\r\nGOP "); number(state->video_bar, 16);
        text("  "); number(state->screen.width, 10);
        text("x"); number(state->screen.height, 10);
        text("  stride "); number(state->screen.stride, 10);
        text(state->screen.red_first ? "  RGBx" : "  BGRx");
    }
    text("\r\nNVMe BAR "); number(state->nvme_bar, 16);
    text("  CC "); number(state->nvme_cc, 16);
    text(" -> 0  PCI "); number(state->pci_before, 16);
    text(" -> "); number(state->pci_after, 16);
    // The HAL checked these records before we got control. Display the
    // evidence without mapping device registers or repeating a transfer.
    const struct dma_proof *dma = &state->dma;
    text("\r\nVT-d unit "); number(dma->unit.base, 16);
    text("  IOTLB "); number(dma->unit.iotlb, 16);
    text("  fault "); number(dma->unit.fault, 16);
    text("\r\nVT-d root "); number(dma->root, 16);
    text("  requester "); number(dma->requester, 16);
    text("  RAM mappings cleared\r\nIdentify ");
    char serial[sizeof dma->controller.serial + 1];
    unsigned length = nvme_serial_length(&dma->controller);
    for (unsigned i = 0; i < length; ++i) serial[i] = dma->controller.serial[i];
    serial[length] = 0;
    text(serial);
    text("  allowed write "); number(dma->answer, 16); text("\r\n");
    denied("Outside buffer ", &dma->outside);
    denied("After revoke   ", &dma->revoked);
}
