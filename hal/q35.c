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
#include "q35/bar.h"
#include "q35/dmar.h"
#include "q35/apic.h"

// The LPC bridge is function 0 of PCI slot 31 on bus zero. Dword
// zero places Intel's vendor ID 8086 below the ICH9 device ID 2918.
enum { LPC = 31 << 3, LPC_ID = 0x29188086 };
enum { COMMAND = 4, MEMORY = 2, DISABLE_INTX = 1 << 10 };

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
    // Every Q35 region except the NVMe BAR is bounded by this 32-bit
    // envelope. The board still checks each against its own narrower
    // decoder. This test says nothing about installed memory.
    if (!cpu_addressable(0, 1ULL << 32)) stop("Q35 address width");
    // Only the Q35 host bridge at 00:00.0 has this PCIEXBAR layout.
    // Read both halves through CF8/CFC without assuming ECAM is usable.
    if (config(0, 0) != 0x29c08086 || config(LPC, 0) != LPC_ID) wrong_board();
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

    // The designated ISA devices sit behind the Q35 ICH9 LPC bridge.
    // A description of some other port cannot arm a second monitor.
    struct console_resources console;
    struct span fadt = state->acpi.fadt, spcr = state->acpi.spcr;
    if (!q35_resources((const uint8_t *)fadt.base, fadt.bytes,
                       (const uint8_t *)spcr.base, spcr.bytes, &console))
        stop("Q35 console resources");
    bind_console(&console);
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

static void check_driver_binding(const struct machine *state, bool mastering);

void enable_probe_master(const struct machine *state) {
    // PCI memory decoding and polling must still match the measured
    // aperture after publishing the VT-d tables and before starting DMA.
    check_driver_binding(state, false);
    unsigned fn = state->dma.requester;
    uint16_t command = config(fn, COMMAND) | BUS_MASTER;
    write_command(fn, command);
    if ((uint16_t)config(fn, COMMAND) != command) {
        block_master(fn);
        stop("NVMe master enable");
    }
}

static uint64_t read_bar(unsigned fn) {
    uint64_t low = config(fn, 0x10);
    return low | (uint64_t)config(fn, 0x14) << 32;
}

static void write_bar(unsigned fn, uint64_t value) {
    write_bar0(fn, (uint32_t)value);
    select_register(fn, 0x14);
    out32(0xcfc, (uint32_t)(value >> 32));
}

static bool interrupts(unsigned fn, uint64_t bytes, struct msix_layout *layout) {
    uint32_t snapshot[64];
    for (unsigned i = 0; i < 64; ++i) snapshot[i] = config(fn, i * 4);
    return q35_msix(snapshot, bytes, layout);
}

static bool extra_decoder(unsigned fn) {
    // BAR0 consumes slots 0 and 1. A controller memory buffer or
    // persistent memory region can add another decoder in slots 2..5.
    return config(fn, 0x18) || config(fn, 0x1c) || config(fn, 0x20) || config(fn, 0x24)
        || (config(fn, 0x30) & 1);
}

static void retire_nvme(struct machine *state, struct q35_bus *bus) {
    unsigned fn = state->dma.requester;
    uint16_t command = config(fn, COMMAND);
    uint64_t raw = read_bar(fn);
    if (!(command & MEMORY) || (command & BUS_MASTER) || (raw & 15) != 4
        || extra_decoder(fn)) stop("NVMe BAR type");
    // BAR0 is 64 bits on the supported controller. Keep PCI bus mastering
    // off. Disable memory decode and mask the interrupt pin before sizing
    // either half. Firmware queues and all inherited RAM remain reserved.
    command |= DISABLE_INTX;
    write_command(fn, command & ~MEMORY);
    if ((uint16_t)config(fn, COMMAND) != (command & ~MEMORY)) stop("NVMe decode");
    write_bar(fn, UINT64_MAX);
    uint64_t mask = read_bar(fn);
    write_bar(fn, raw);
    if (read_bar(fn) != raw) stop("NVMe BAR restore");

    // The only other memory decoders on this topology are standard
    // VGA BAR0 and BAR2, and the on-board AHCI function's BAR5.
    struct bar_limits *limits = &bus->peers;
    limits->address_bits = cpu_physical_bits();
    limits->ecam = state->ecam;
    if (state->video_requester && (config(state->video_requester, COMMAND) & MEMORY))
        limits->vga_regs = config(state->video_requester, 0x18);
    if (config(0xfa, 0) == 0x29228086 && (config(0xfa, COMMAND) & MEMORY))
        limits->ahci = config(0xfa, 0x24);
    if (!q35_apic_pages(limits, &state->apics)) stop("APIC register pages");
    if (!q35_bar(raw, mask, limits, &bus->nvme)) stop("NVMe BAR");
    // All decoders are known and BAR0 is still disabled. Check every
    // DMAR register extent against this inventory under the inherited
    // identity map. No pointer into ACPI survives this lookup.
    if (!q35_dmar((const uint8_t *)state->acpi.dmar.base, state->acpi.dmar.bytes, bus,
                  fn, &state->dma.unit.base)) stop("VT-d routing");
    if (!interrupts(fn, bus->nvme.bytes, &state->msix)) stop("NVMe interrupt mode");
    state->nvme_bar = bus->nvme.base;
    state->nvme_bytes = bus->nvme.bytes;
    write_command(fn, command);
    if ((uint16_t)config(fn, COMMAND) != command) stop("NVMe decode restore");
    state->nvme_cap = *(volatile uint64_t *)(bus->nvme.base + CAP);
    if (!nvme_queue_supported(state->nvme_cap, 8)) stop("NVMe capabilities");
    state->nvme_cc = *(volatile uint32_t *)(bus->nvme.base + CC);
    if (state->nvme_cc == UINT32_MAX) stop("NVMe absent");
    state->pci_after = stop_nvme(state, false);
}

uint16_t stop_nvme(const struct machine *state, bool mastering) {
    check_driver_binding(state, mastering);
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

static uint32_t display_bar(uint32_t fn, struct span *decoded) {
    // CPU writes to video memory need memory decoding, never bus mastering.
    // BAR0 on QEMU standard VGA is a 32-bit prefetchable memory BAR (8).
    uint16_t command = block_master(fn);
    uint32_t bar = config(fn, 0x10);
    if (!(command & MEMORY)) return 0;
    if ((bar & 15) != 8 || (config(fn, 0x30) & 1)) stop("VGA decoder");

    // Size the BAR while its decoder is OFF. PCI leaves the low address
    // bits hardwired to zero. Writing all ones reveals which bits stick.
    // No other CPU or interrupt can change the selector during startup.
    write_command(fn, command & ~MEMORY);
    if ((uint16_t)config(fn, COMMAND) != (command & ~MEMORY)) {
        write_command(fn, command);
        block_master(fn);
        stop("VGA sizing");
    }
    write_bar0(fn, UINT32_MAX);
    uint32_t mask = config(fn, 0x10) & ~15u;
    // Restore the original base before allowing memory accesses again.
    // The expected 16 MiB window has 24 low zero bits (0xff000000).
    write_bar0(fn, bar);
    if (config(fn, 0x10) != bar) stop("VGA BAR restore");
    // An unsupported display still owns its decode range. Keep it out of
    // NVMe even when we decline to map a single pixel.
    uint32_t size = -mask;
    if (!size || (size & (size - 1)) || ((bar & ~15u) & (size - 1))) stop("VGA BAR");
    *decoded = (struct span){bar & ~15u, size};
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
    static struct q35_bus bus;
    unsigned nvme = 0, vga = 0;
    bool unsupported = false;
    for (unsigned fn = 0; fn < 256; ++fn) {
        uint32_t id = config(fn, 0);
        if (id == UINT32_MAX) continue;
        pci_mark(&bus.present, fn);
        uint32_t type = config(fn, 8) >> 8;
        uint16_t before = config(fn, COMMAND);
        block_master(fn);
        if ((!fn && id == 0x29c08086) || (fn == LPC && id == LPC_ID)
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
    state->dma.nsid = route.nsid;
    // Configuration dword zero carries the PCI vendor in its low half.
    state->dma.pci_vendor = (uint16_t)config(nvme, 0);
    state->video_requester = vga;
    if (!state->acpi.dmar.bytes) stop("VT-d missing or unsupported");
    if (!state->acpi.madt.bytes || !q35_madt((const uint8_t *)state->acpi.madt.base, state->acpi.madt.bytes,
                                        &state->apics)) stop("Q35 MADT");
    uint64_t apic_base;
    unsigned id = cpu_apic_id(&apic_base);
    if (!xapic_mode(&state->apics, id, apic_base)) stop("xAPIC mode");
    if (vga) state->video_bar = display_bar(vga, &bus.peers.video);
    retire_nvme(state, &bus);
}

static void check_driver_binding(const struct machine *state, bool mastering) {
    // A BAR's hardware size cannot change on this non-hotplug fixture.
    // Check its assignment, capability chain, interrupt state and decode
    // again before touching the mapped device or giving it any authority.
    unsigned fn = state->dma.requester;
    struct msix_layout current;
    uint16_t expected = MEMORY | DISABLE_INTX | (mastering ? BUS_MASTER : 0);
    if (!is_nvme(config(fn, 0), config(fn, 8) >> 8)
        || (config(fn, 0xc) & 0xff0000) || extra_decoder(fn)
        || (config(fn, COMMAND) & (MEMORY | DISABLE_INTX | BUS_MASTER)) != expected
        || read_bar(fn) != (state->nvme_bar | 4)
        || !interrupts(fn, state->nvme_bytes, &current)
        || current.table != state->msix.table || current.pba != state->msix.pba
        || current.vectors != state->msix.vectors || current.capability != state->msix.capability
        || *(volatile uint64_t *)(state->nvme_bar + CAP) != state->nvme_cap) {
        block_master(fn);
        stop("NVMe driver binding");
    }
}

#define CTRL32(offset) (*(volatile uint32_t *)(state->nvme_bar + (offset)))
#define CTRL64(offset) (*(volatile uint64_t *)(state->nvme_bar + (offset)))

uint32_t driver_namespace(const struct machine *state) {
    return state->dma.nsid;
}

void driver_dma_start(const struct machine *state, uintptr_t frames[5], bool io) {
    check_driver_binding(state, false);
    if (CTRL32(CC) || (CTRL32(CSTS) & 3))
        stop("NVMe driver inherited state");

    driver_grant(frames, io, &state->dma);
    enable_probe_master(state);
}

static void retire_queues(const struct machine *state, bool mastering) {
    stop_nvme(state, mastering);
    check_driver_binding(state, false);
    CTRL64(ASQ) = 0;
    CTRL64(ACQ) = 0;
    CTRL32(AQA) = 0;
    bool stopped = !CTRL64(ASQ) && !CTRL64(ACQ) && !CTRL32(AQA)
        && !CTRL32(CC) && !(CTRL32(CSTS) & 3);

    if (!stopped) stop("NVMe queues still bound");
    driver_revoke(&state->dma);
}

void driver_dma_stop(const struct machine *state) {
    // The driver is off CPU. Disable even on an exception, including
    // a fault before CC.EN was set. Do not trust a completion as a fence.
    retire_queues(state, true);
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
    if (!vtd_clean(&state->dma.unit)) stop("GO VT-d");
    retire_queues(state, false);
}
