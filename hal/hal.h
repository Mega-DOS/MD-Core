// hal/hal.h  |  Expose machine operations to kernel startup and the monitor.
//
// This interface separates the order of startup from the x86 instructions
// that implement it. See docs/README.md for the machine state at each step.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "../boot/stage0.h"

// Startup writes this evidence in stages. CR3 identifies our page-table
// root. nvme_bar is a historical register address, no longer mapped when
// STATUS runs. The monitor reads the saved numbers without touching NVMe.
struct machine {
    uint64_t cr3, nvme_bar;
    uint32_t free_pages, image_pages, tables, nvme_cc;
    uint16_t pci_before, pci_after;
};

void serial_init(void);
void serial_write(uint8_t byte);
// Widen input to int so every byte (including 00 and FF) remains data.
// Negative values are out-of-band line conditions from the UART.
enum { SERIAL_BREAK = -1, SERIAL_ERROR = -2 };
int serial_read(void);
uint64_t serial_interrupts(void);
[[noreturn]] void stop(const char *reason);
void install_exceptions(void);
void contain_devices(struct machine *state);
void protect_image(const struct handoff *boot, struct machine *state);
void route_serial(void);

// REGS samples the running monitor. There is no interrupted user process.
struct registers {
    uintptr_t cr0, cr3, cr4, rsp;
    uint16_t cs;
};
void read_registers(struct registers *regs);
