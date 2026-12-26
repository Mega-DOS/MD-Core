// hal/hal.h  |  Expose machine operations to kernel startup and the monitor.
//
// This interface separates the order of startup from the x86 instructions
// that implement it. See docs/README.md for the machine state at each step.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "console.h"
#include "../driver/nvme.h"
#include "q35/msix.h"
#include "q35/madt.h"
#include "q35/resources.h"
#include "q35/vtd_layout.h"
#include "../microkernel/memory.h"
#include "../display/surface.h"

// One record per denied device write. Save both halves of the VT-d
// fault before acknowledging it. The monitor cannot read device registers.
struct dma_fault {
    uint64_t address, info;
};

struct dma_proof {
    struct vtd_unit unit;
    uint64_t root, answer;
    struct dma_fault outside, revoked;
    uint8_t requester; // One segment, bus zero. The low byte selects a context.
    uint16_t pci_vendor;
    uint32_t nsid;
    struct nvme_identity controller;
};

// Numeric extents only. Parse their contents before replacing the
// firmware identity map. A zero length means the table was absent.
struct acpi_tables { struct span dmar, madt, fadt, spcr; };

// Startup writes this evidence in stages. CR3 identifies our page-table
// root. nvme_bar is a historical register address, no longer mapped when
// STATUS runs. The monitor reads the saved numbers without touching NVMe.
struct machine {
    uint64_t cr3, nvme_bar, nvme_bytes, nvme_cap;
    struct msix_layout msix;
    struct ledger memory;
    struct madt apics;
    struct acpi_tables acpi;
    struct span ecam; // Numeric PCI configuration extent, never a live pointer.
    uint32_t tables, nvme_cc;
    uint16_t pci_before, pci_after;
    struct dma_proof dma;
    uint32_t video_bar;
    uint8_t video_requester; // Zero means no VGA endpoint on this root bus.
    struct surface screen; // Null pixels keep the monitor on serial alone.
};

void serial_init(void);
void bind_console(const struct console_resources *resources);
uint64_t serial_interrupts(void);
void install_exceptions(void);
void account_board(const struct handoff *boot, struct machine *state);
void contain_devices(const struct handoff *boot, struct machine *state);
void prove_dma(struct machine *state);
// Only the standard 16 MiB QEMU VGA window is eligible on this fixture.
enum { VGA_BYTES = 16 * 1024 * 1024 };
size_t video_span(const struct video_mode *mode, const struct machine *state);
void protect_image(const struct handoff *boot, struct machine *state);
void route_console(const struct machine *state);
// REGS samples the running monitor. There is no interrupted user process.
struct registers {
    uintptr_t cr0, cr3, cr4, rsp;
    uint32_t features, extended, physical_bits, line_bytes;
    uint16_t cs;
};
void read_registers(struct registers *regs);
