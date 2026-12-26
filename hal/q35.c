// hal/q35.c  |  Retire inherited device access on the disposable Q35 machine.
//
// Retire OVMF's NVMe queues before the native DMA check. Only the HAL
// can restart this one PCI function. See docs/dma.md and docs/driver-dma.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "dma.h"
#include "nvme_regs.h"
#include "board.h"
#include "cpu.h"
#include "q35/discovery.h"
#include "q35/route.h"

enum { COMMAND = 4, MEMORY = 2 };

static void select_register(uint32_t function, unsigned offset) {
    // PCI configuration uses two ports. Write the selector to CF8 and read
    // a 32-bit value from CFC. Bit 31 enables the access. On bus zero the
    // selector is (device << 3) | function. Each function gets 256 bytes.
    uint32_t address = 0x80000000 | (function << 8) | offset;
    out32(0xcf8, address);
}

static uint32_t config(uint32_t function, unsigned offset) {
    select_register(function, offset);
    return in32(0xcfc);
}

void account_board(const struct handoff *boot, struct machine *state) {
    // Only the Q35 host bridge at 00:00.0 has this PCIEXBAR layout.
    // Read both halves through CF8/CFC without assuming ECAM is usable.
    if (config(0, 0) != 0x29c08086) stop("expected Q35");
    uint64_t decoder = config(0, 0x60);
    decoder |= (uint64_t)config(0, 0x64) << 32;

    // The QEMU fw_cfg selector resets the read cursor. Verify item 0
    // ("QEMU") before fetching item 3, the installed byte count, LE.
    // Neither read uses firmware services or the DMA interface.
    out16(0x510, 0);
    for (unsigned i = 0; i < 4; ++i)
        if (in8(0x511) != "QEMU"[i]) stop("Q35 fw_cfg");
    out16(0x510, 3);
    uint64_t installed = 0;
    for (unsigned shift = 0; shift < 64; shift += 8)
        installed |= (uint64_t)in8(0x511) << shift;
    const char *reason = q35_memory(boot, (uintptr_t)boot, installed, decoder, 0, state);
    if (reason) stop(reason);
}

static void write_command(uint32_t fn, uint16_t command) {
    // Write only Command. A dword write could acknowledge PCI status bits.
    select_register(fn, COMMAND);
    out16(0xcfc, command);
}

static void write_bar0(uint32_t fn, uint32_t bar) {
    select_register(fn, 0x10);
    out32(0xcfc, bar);
}

static uint16_t block_master(uint32_t function) {
    // A bus master can initiate memory transfers independently of the CPU.
    // Clear its permission, then read back what the device actually accepted.
    uint16_t command = config(function, COMMAND) & ~BUS_MASTER;
    write_command(function, command);
    uint16_t actual = config(function, COMMAND);
    if (actual & BUS_MASTER) stop("PCI bus mastering");
    return actual;
}

// The probe polls for completions. Mask the PCI interrupt pin (bit 10)
// and require MSI-X disabled in the pinned controller's capability at
// 0x40. A controller with a different layout needs its own checks.
void enable_probe_master(const struct machine *state) {
    unsigned fn = state->dma.requester;
    uint32_t msix = config(fn, 0x40);
    if ((config(fn, 0x34) & 255) != 0x40 || (msix & 0x800000ff) != 0x11)
        stop("NVMe interrupt mode");
    uint16_t command = config(fn, COMMAND) | (1 << 10) | BUS_MASTER;
    write_command(fn, command);
    if ((uint16_t)config(fn, COMMAND) != command) stop("NVMe master enable");
}

static void retire_nvme(struct machine *state) {
    unsigned fn = state->dma.requester;
    // A base address register (BAR) locates the controller's registers.
    // Strip the four attribute bits. A 64-bit BAR uses the next 32-bit register
    // for the high half of the address.
    uint32_t bar = config(fn, 0x10);
    uint64_t base = bar & ~15u;
    if ((bar & 7) == 4) base |= (uint64_t)config(fn, 0x14) << 32;
    else if (bar & 7) stop("NVMe BAR type");
    state->nvme_bar = base;
    if (!(state->pci_before & MEMORY) || base < RAM_BYTES || (base & (PAGE - 1))
        || base >= (1ULL << 46)
        // Two register pages and two MSI-X pages on this QEMU model.
        || !outside_ecam(state->ecam, base, 4 * PAGE)) stop("NVMe BAR");
    state->nvme_cc = *(volatile uint32_t *)(base + CC);
    if (state->nvme_cc == UINT32_MAX) stop("NVMe absent");
    state->pci_after = stop_nvme(state);
}

uint16_t stop_nvme(const struct machine *state) {
    unsigned fn = state->dma.requester;
    uintptr_t base = state->nvme_bar;
    // The caller has mapped the controller. In the pinned QEMU model CC.EN 1->0
    // drains namespaces and deletes queues. Never adopt firmware's queues.
    // CC is controller configuration. CSTS is controller status. Each
    // volatile access must reach the device, including every poll below.
    volatile uint32_t *cc = (volatile uint32_t *)(base + CC);
    volatile uint32_t *csts = (volatile uint32_t *)(base + CSTS);
    // Request disable. Wait for Ready (bit 0) to drop. Fail on Fatal Status
    // (bit 1), failed readback or timeout. The poll count bounds the wait.
    // Elapsed time alone cannot tell us the queues have stopped.
    *cc = 0;
    for (unsigned i = 0; i < 1000000; ++i) {
        if (!(*csts & 1)) {
            if (*cc || (*csts & 3)) break;
            return block_master(fn);
        }
        cpu_pause();
    }
    block_master(fn);
    stop("NVMe reset");
}

static bool separate_register_page(uint32_t bar, uint32_t framebuffer) {
    // A 4 KiB aligned page cannot straddle a 16 MiB window boundary.
    return bar && !(bar & (PAGE - 1)) && (bar & ~(VGA_BYTES - 1u)) != framebuffer;
}

static uint32_t display_bar(uint32_t fn) {
    // CPU writes to video memory need memory decoding, never bus mastering.
    // BAR0 on QEMU standard VGA is a 32-bit prefetchable memory BAR (8).
    uint16_t command = block_master(fn);
    uint32_t bar = config(fn, 0x10);
    if (!(command & MEMORY) || (bar & 15) != 8) return 0;

    // Size the BAR while its decoder is OFF. PCI leaves the low address
    // bits hardwired to zero. Writing all ones reveals which bits stick.
    // No other CPU or interrupt can change the selector during startup.
    write_command(fn, command & ~MEMORY);
    if ((uint16_t)config(fn, COMMAND) != (command & ~MEMORY)) {
        write_command(fn, command);
        block_master(fn);
        return 0;
    }
    write_bar0(fn, UINT32_MAX);
    uint32_t mask = config(fn, 0x10) & ~15u;
    // Restore the original base before allowing memory accesses again.
    // The expected 16 MiB window has 24 low zero bits (0xff000000).
    write_bar0(fn, bar);
    if (config(fn, 0x10) != bar) return 0;
    write_command(fn, command);
    if (block_master(fn) != command || mask != ~(VGA_BYTES - 1u)) return 0;
    // On standard VGA, BAR2 is a 4 KiB register page. The only other
    // low memory BAR on this fixture is AHCI BAR5 (also one page).
    // Neither may decode inside the aligned 16 MiB framebuffer. A live
    // option ROM at offset 0x30 would introduce another unsupported window.
    uint32_t base = bar & ~15u, registers = config(fn, 0x18);
    if (!separate_register_page(registers, base) || (config(fn, 0x30) & 1)) return 0;
    if (config(0xfa, 0) == 0x29228086 && (config(0xfa, COMMAND) & MEMORY)) {
        uint32_t ahci = config(0xfa, 0x24);
        if (!separate_register_page(ahci, base)) return 0;
    }
    return base;
}

// Ignore only the revision byte at offset 8. Compare class, subclass
// and programming interface as well as both PCI identifiers.
static bool is_nvme(uint32_t id, uint32_t type) {
    return id == 0x00101b36 && type == 0x010802;
}

static bool is_vga(uint32_t id, uint32_t type) {
    return id == 0x11111234 && type == 0x030000;
}

void contain_devices(const struct handoff *boot, struct machine *state) {
    // Finish the scan even after finding an extra endpoint. Clear every
    // bus-master bit before accepting a route or touching a device BAR.
    unsigned nvme = 0, vga = 0;
    bool unsupported = false;
    for (unsigned fn = 0; fn < 256; ++fn) {
        uint32_t id = config(fn, 0);
        if (id == UINT32_MAX) continue;
        uint32_t type = config(fn, 8) >> 8;
        uint16_t before = config(fn, COMMAND);
        block_master(fn);
        if ((!fn && id == 0x29c08086) || (fn == 0xf8 && id == 0x29188086)
            || (fn == 0xfa && id == 0x29228086) || (fn == 0xfb && id == 0x29308086))
            continue;
        // Header Type at byte 0x0e must describe a single-function
        // endpoint. Bridges and multifunction devices need a wider policy.
        if ((fn & 7) || fn < 8 || fn >= 0xf8 || (config(fn, 0xc) & 0xff0000))
            unsupported = true;
        else if (!nvme && is_nvme(id, type)) {
            nvme = fn;
            state->pci_before = before;
        } else if (!vga && is_vga(id, type))
            vga = fn;
        else unsupported = true;
    }
    if (unsupported) stop("unsupported PCI device");
    if (!nvme) stop("missing NVMe");
    struct boot_route route;
    if (!q35_boot_route(boot, nvme, &route)) stop("boot PCI route");
    state->dma.requester = nvme;
    state->video_requester = vga;
    retire_nvme(state);
    if (vga) state->video_bar = display_bar(vga);
}

static void check_driver_binding(const struct machine *state, bool mastering) {
    // Recheck the exact binding before touching the temporary MMIO map.
    // The pinned 64-bit BAR has a 16 KiB aperture. Only its first two
    // pages go to the driver. Require the MSI-X table and pending bits
    // on the other two pages with MSI-X disabled and INTx blocked.
    unsigned fn = state->dma.requester;
    uint32_t low = config(fn, 0x10);
    uintptr_t base = ((uintptr_t)config(fn, 0x14) << 32) | (low & ~15u);
    if (!is_nvme(config(fn, 0), config(fn, 8) >> 8)
        || (low & 7) != 4 || base != state->nvme_bar || (base & (4 * PAGE - 1))
        || base < RAM_BYTES || base >= (1ULL << 46)
        || (config(fn, 0x34) & 255) != 0x40 || (config(fn, 0x40) & 0x800000ff) != 0x11
        || config(fn, 0x44) != NVME_REGISTER_PAGES * PAGE
        || config(fn, 0x48) != (NVME_REGISTER_PAGES + 1) * PAGE
        || (config(fn, COMMAND) & 0x406) != (0x402u | (mastering ? BUS_MASTER : 0))) {
        block_master(fn);
        stop("NVMe driver binding");
    }
}

#define CTRL32(offset) (*(volatile uint32_t *)(state->nvme_bar + (offset)))
#define CTRL64(offset) (*(volatile uint64_t *)(state->nvme_bar + (offset)))

void driver_dma_start(const struct machine *state, uintptr_t frames[5], bool io) {
    check_driver_binding(state, false);
    if (CTRL32(CC) || (CTRL32(CSTS) & 3))
        stop("NVMe driver inherited state");

    driver_grant(frames, io, state->dma.requester);
    enable_probe_master(state);
}

static void retire_queues(const struct machine *state) {
    stop_nvme(state);
    check_driver_binding(state, false);
    CTRL64(ASQ) = 0;
    CTRL64(ACQ) = 0;
    CTRL32(AQA) = 0;
    bool stopped = !CTRL64(ASQ) && !CTRL64(ACQ) && !CTRL32(AQA)
        && !CTRL32(CC) && !(CTRL32(CSTS) & 3);

    if (!stopped) stop("NVMe queues still bound");
    driver_revoke(state->dma.requester);
}

void driver_dma_stop(const struct machine *state) {
    // The driver is off CPU. Disable even on an exception, including
    // a fault before CC.EN was set. Do not trust a completion as a fence.
    check_driver_binding(state, true);
    retire_queues(state);
}

void quiesce_devices(const struct machine *state) {
    // The monitor runs between driver invocations. Nothing may still be
    // mastering the bus. Recheck all functions on this single-bus board
    // before repeating the controller reset and VT-d drain with DMA off.
    for (unsigned fn = 0; fn < 256; ++fn) {
        if (config(fn, 0) != UINT32_MAX && (config(fn, COMMAND) & BUS_MASTER)) {
            block_master(fn);
            stop("GO active bus master");
        }
    }
    unsigned video = state->video_requester;
    if (video && (!is_vga(config(video, 0), config(video, 8) >> 8)
        || (state->video_bar && (config(video, 0x10) != (state->video_bar | 8)
                                || !(config(video, COMMAND) & MEMORY)))))
        stop("GO VGA binding");
    check_driver_binding(state, false);
    if (!vtd_clean()) stop("GO VT-d");
    retire_queues(state);
}
