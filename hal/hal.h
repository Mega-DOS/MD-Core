// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
#pragma once
#include "../boot/stage0.h"

struct machine {
    uint64_t cr3, nvme_bar;
    uint32_t free_pages, image_pages, tables, nvme_cc;
    uint16_t pci_before, pci_after;
};

void serial_init(void);
void serial_write(uint8_t byte);
enum { SERIAL_BREAK = -1, SERIAL_ERROR = -2 };
int serial_read(void);
uint64_t serial_interrupts(void);
[[noreturn]] void stop(const char *reason);
void install_exceptions(void);
void contain_devices(struct machine *state);
void protect_image(const struct handoff *boot, struct machine *state);
void route_serial(void);

struct registers {
    uintptr_t cr0, cr3, cr4, rsp;
    uint16_t cs;
};
void read_registers(struct registers *regs);
