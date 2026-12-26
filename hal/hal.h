// hal/hal.h  |  Expose machine operations to kernel startup and the monitor.
//
// This interface separates the order of startup from the x86 instructions
// that implement it. See docs/README.md for the machine state at each step.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "../boot/stage0.h"
#include "../display/surface.h"

// One record per denied device write. Save both halves of the VT-d
// fault before acknowledging it. The monitor cannot read device registers.
struct dma_fault {
    uint64_t address, info;
};

struct dma_proof {
    uint64_t root, answer;
    struct dma_fault outside, revoked;
    uint16_t requester;
    char serial[7]; // The six significant bytes of the pinned serial and a NUL.
};

// Startup writes this evidence in stages. CR3 identifies our page-table
// root. nvme_bar is a historical register address, no longer mapped when
// STATUS runs. The monitor reads the saved numbers without touching NVMe.
struct machine {
    uint64_t cr3, nvme_bar;
    uint32_t free_pages, image_pages, tables, nvme_cc;
    uint16_t pci_before, pci_after;
    struct dma_proof dma;
    uint32_t video_bar;
    struct surface screen; // Null pixels keep the monitor on serial alone.
};

void serial_init(void);
void serial_write(uint8_t byte);
// During binary output, stop the sender on a latched line condition.
bool serial_write_data(uint8_t byte);
// Widen input to int so every byte (including 00 and FF) remains data.
// Negative values are out-of-band line conditions from the UART.
enum { SERIAL_BREAK = -1, SERIAL_ERROR = -2 };
// A keyboard Enter and a serial CR have the same byte value but belong
// to separate command lines. Keep the source attached through dispatch.
enum source { COM1, KEYBOARD };
struct input { enum source source; int byte; };
struct input console_read(void);
// While a transfer owns the console, ignore local typing. On a failed
// transfer, wait for the Q35 adapter to replace the entire byte stream.
int serial_read(void);
bool process_break(void);
int serial_after_reset(void);
uint64_t serial_interrupts(void);
[[noreturn]] void stop(const char *reason);
void install_exceptions(void);
void contain_devices(struct machine *state);
void prove_dma(struct machine *state);
// Only the standard 16 MiB QEMU VGA window is eligible on this fixture.
enum { VGA_BYTES = 16 * 1024 * 1024 };
size_t video_span(const struct video_mode *mode, const struct machine *state);
void protect_image(const struct handoff *boot, struct machine *state);
void route_console(bool have_screen);
// Armed Stage 0 monitor only. The trusted page and operator address are distinct.
[[noreturn]] void raw_handoff(const struct machine *state, uintptr_t page, uintptr_t entry);

// REGS samples the running monitor. There is no interrupted user process.
struct registers {
    uintptr_t cr0, cr3, cr4, rsp;
    uint16_t cs;
};
void read_registers(struct registers *regs);
