"""tools/check_driver_dma.py  |  Inspect live and retired Q35 driver mappings.

Use QMP during READ, before a deliberate fault and after each return to the monitor.
See ../hal/docs/driver-dma.md for the single-controller fixture.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

import re
import time

from check_guest import (check_vtd, nvme_requester, pci_function, physical, region_range,
                         require, vtd_aperture)


PAGE = 4096
PRESENT, WRITE, USER = 1, 2, 4
DEVICE = 0x18  # PWT and PCD: uncached device registers.
NX = 1 << 63


def nvme_aperture(port, pci, requester):
    """Read the assigned BAR and its QMP aperture, independent of the HAL."""
    command, = physical(port, pci + 4, "h")
    low, = physical(port, pci + 0x10, "w")
    require(command & 2 and low & 1 == 0, "NVMe memory BAR is not decoded")
    kind = low & 6
    require(kind in (0, 4) and low & 8 == 0, "Unsupported NVMe BAR type")
    base = low & 0xfffffff0
    if kind == 4:
        high, = physical(port, pci + 0x14, "w")
        base |= high << 32
    require(base and base % PAGE == 0, "Invalid assigned NVMe BAR address")

    devices = port.execute("query-pci")
    matches = [device for bus in devices for device in bus["devices"]
               if device["id"]["vendor"] == 0x1b36
               and device["id"]["device"] == 0x0010]
    require(len(matches) == 1 and matches[0]["bus"] == 0
            and matches[0]["slot"] << 3 | matches[0]["function"] == requester,
            "QMP NVMe device differs from the assigned ECAM function")
    bars = [region for region in matches[0]["regions"]
            if region.get("bar") == 0 and region.get("type") == "memory"]
    require(len(bars) == 1 and bars[0]["size"] >= PAGE
            and bars[0]["size"] % PAGE == 0, "Invalid QMP NVMe BAR0 size")
    mapped, size = region_range(port, "nvme-bar0")
    require(mapped == base and size == bars[0]["size"],
            "Assigned NVMe BAR0 differs from QMP aperture")
    return base, size


def msix_pages(port, pci, bar_base, bar_size):
    """Boundedly walk PCI capabilities and return every MSI-X backing page."""
    status, = physical(port, pci + 6, "h")
    require(status & 0x10, "NVMe PCI capabilities are absent")
    pointer, = physical(port, pci + 0x34, "b")
    seen = set()
    capability = None
    while pointer:
        pointer &= 0xfc
        require(0x40 <= pointer <= 0xfc and pointer not in seen,
                "Invalid or looping NVMe capability list")
        seen.add(pointer)
        ident, nxt = physical(port, pci + pointer, "b", 2)
        if ident == 0x11:
            require(capability is None, "Multiple NVMe MSI-X capabilities")
            capability = pointer
        pointer = nxt
    require(capability is not None, "NVMe MSI-X capability is missing")
    control, = physical(port, pci + capability + 2, "h")
    table, = physical(port, pci + capability + 4, "w")
    pba, = physical(port, pci + capability + 8, "w")
    require(control & 0x8000 == 0, "NVMe MSI-X must remain disabled")
    vectors = (control & 0x7ff) + 1
    intervals = []
    for encoded, length in ((table, vectors * 16), (pba, ((vectors + 63) // 64) * 8)):
        bir, offset = encoded & 7, encoded & ~7
        require(bir == 0 and length > 0 and offset + length <= bar_size,
                "NVMe MSI-X region is outside BAR0")
        intervals.append((bar_base + offset, bar_base + offset + length))
    pages = set()
    for start, end in intervals:
        pages.update(range(start & -PAGE, (end + PAGE - 1) & -PAGE, PAGE))
    require(pages and all(bar_base <= page and page + PAGE <= bar_base + bar_size
                          for page in pages), "NVMe MSI-X page exceeds BAR0")
    return capability, intervals, pages


def leaf_entry(port, root, address):
    """Return the x86-64 leaf PTE for one address, or None if it is unmapped."""
    table = root & 0xffffffffff000
    for shift in (39, 30, 21):
        entry, = physical(port, table + 8 * ((address >> shift) & 0x1ff))
        if not entry & PRESENT:
            return None
        require(not entry & 0x80, "Unexpected large page in device mapping")
        table = entry & 0xffffffffff000
    entry, = physical(port, table + 8 * ((address >> 12) & 0x1ff))
    return entry if entry & PRESENT else None


def require_private_frames_unmapped(port, root, private):
    """Walk every active CPU table and reject any alias of MSI-X backing."""
    pending = [(root & 0xffffffffff000, 39)]
    visited = set()
    while pending:
        table, shift = pending.pop()
        if table in visited:
            continue
        visited.add(table)
        for entry in physical(port, table, count=512):
            if not entry & PRESENT:
                continue
            frame = entry & 0xffffffffff000
            if shift == 12:
                require(frame not in private,
                        f"MSI-X backing page {frame:#x} is mapped into the guest")
            elif entry & 0x80:
                length = 1 << shift
                require(not any(frame <= page < frame + length for page in private),
                        "Large CPU mapping exposes an MSI-X backing page")
            else:
                pending.append((frame, shift - 9))


def check_active_bar(port, root):
    function = pci_function(port, "NVMe")
    pci = function.configuration
    base, size = nvme_aperture(port, pci, function.requester)
    capability, intervals, private = msix_pages(port, pci, base, size)
    user_base = 0x40200000
    for index in range(2):
        expected = base + index * PAGE
        entry = leaf_entry(port, root, user_base + index * PAGE)
        require(entry is not None and entry & 0xffffffffff000 == expected
                and entry & (PRESENT | WRITE | USER | DEVICE) ==
                (PRESENT | WRITE | USER | DEVICE) and entry & NX,
                f"Driver mapping for NVMe BAR page {index} has wrong frame or rights")
        alias = leaf_entry(port, root, expected)
        require(alias is not None and alias & 0xffffffffff000 == expected
                and alias & (PRESENT | WRITE | USER | DEVICE) ==
                (PRESENT | WRITE | DEVICE) and alias & NX,
                f"Supervisor identity alias for NVMe BAR page {index} has wrong rights")
    require_private_frames_unmapped(port, root, private)
    print(f"QMP    live NVMe BAR0 {base:X}+{size:X}; MSI-X cap {capability:X}, "
          f"{len(private)} private pages; two driver pages and supervisor aliases checked")


def check_retired_bar(port, function, base, size, unit):
    pci = function.configuration
    _, _, private = msix_pages(port, pci, base, size)
    regs = port.hmp("info registers")
    root = int(re.search(r"CR3=([0-9a-f]+)", regs)[1], 16)
    for address in (0x40200000, 0x40201000, base, base + PAGE, unit.base):
        require(leaf_entry(port, root, address) is None,
                f"Retired guest retains a device mapping at {address:#x}")
    require_private_frames_unmapped(port, root, private)
    print("QMP    retired driver, NVMe BAR, MSI-X and VT-d mappings are absent")


def check_live_binding(port, *, interrupt=False, read=False):
    """Freeze the running driver and walk the CPU and device views."""
    sid = nvme_requester(port)
    unit = vtd_aperture(port)
    if read:
        # Keep the initial burst below one sector. At 8192 B/s the
        # first two sectors could finish before the host froze ring 3.
        # Lift the limit as soon as QMP captures the actual grant.
        port.execute("block_set_io_throttle", device="d", bps=0, bps_rd=4096,
                     bps_wr=0, iops=0, iops_rd=0, iops_wr=0)
    port.write(b"READ 1\r\n" if read else b"TEST DRIVERFAULT\r\n")
    deadline = time.monotonic() + 3
    while True:
        require(time.monotonic() < deadline, "Did not observe the live driver")
        if "CPL=3" not in port.hmp("info registers"):
            continue
        port.execute("stop")
        regs = port.hmp("info registers")
        if "CPL=3" in regs:
            break
        port.execute("cont")

    def descend(table, slot):
        entry, = physical(port, table + 8 * slot)
        require(entry & 1, "Missing table while walking live binding")
        return entry & 0xffffffffff000

    try:
        # CPU virtual 40200000 and device address 20000000 use different
        # roots. Both should lead to the same physical DMA pages.
        root = int(re.search(r"CR3=([0-9a-f]+)", regs)[1], 16)
        check_active_bar(port, root)
        alias = leaf_entry(port, root, unit.base)
        require(alias is not None and alias & 0xffffffffff000 == unit.base
                and alias & (PRESENT | WRITE | USER | DEVICE | NX) ==
                (PRESENT | WRITE | DEVICE | NX),
                "Live VT-d CPU mapping must be a supervisor-only device page")
        print(f"QMP    live VT-d supervisor mapping at {unit.base:X}")
        for slot in (0, 1, 1):
            root = descend(root, slot)
        cpu = physical(port, root, count=512)
        dma_root = check_vtd(port, unit)
        root_entries = physical(port, dma_root, count=512)
        # Legacy root entries index the bus; each context table indexes
        # the requester within that bus. Entries in both tables are 16 bytes.
        require(root_entries[0] & 1 and not any(root_entries[1:]),
                "Expected a VT-d root entry for bus 0 only")
        contexts = physical(port, root_entries[0] & 0xffffffffff000, count=512)
        require([i for i, entry in enumerate(contexts[::2]) if entry & 1] == [sid],
                "Expected only the NVMe requester in the live VT-d context table")
        require(contexts[2 * sid] & 0xfff == 1 and contexts[2 * sid + 1] == 0x101,
                "Wrong VT-d context type, depth or domain")
        table = contexts[2 * sid] & 0xffffffffff000
        for slot in (0, 256):
            table = descend(table, slot)
        dma = physical(port, table, count=512)
        slots = [0, 1, 2, 3, 4] if read else [0, 1, 4]
        reports = list(range(7, 12)) if read else [7]
        require([i for i, p in enumerate(cpu) if p] == [0, 1, *(2 + i for i in slots), *reports],
                "Unexpected CPU grant during driver run")
        require([i for i, p in enumerate(dma) if p] == slots,
                "Unexpected DMA grant during driver run")
        require(len({dma[i] & 0xffffffffff000 for i in slots}) == len(slots),
                "Queue or answer pages overlap")
        for index in slots:
            rights = 1 if index in (0, 2) else 2
            page = cpu[2 + index]
            require(page & 7 == (7 if rights == 1 else 5) and page >> 63,
                    "Wrong CPU permissions for a queue or answer")
            require(dma[index] == (page & 0xffffffffff000) | rights, "DMA mapping or rights")
        private = {cpu[i] & 0xffffffffff000 for i in reports}
        require(len(private) == len(reports) and all(cpu[i] & 7 == 7 and cpu[i] >> 63 for i in reports)
                and private.isdisjoint(entry & 0xffffffffff000 for entry in dma if entry),
                "Private report pages overlap a DMA grant or have incorrect permissions")
        queues = "admin and I/O queues" if read else "admin queues"
        print(f"QMP    live requester {sid:X} grants only {queues} and answer for DMA")
        if interrupt:
            # Queue BREAK while paused in ring 3 with the binding live.
            # The next timer tick should stop the driver before its fault.
            port.execute("chardev-send-break", id="com1")
    finally:
        if read:
            port.execute("block_set_io_throttle", device="d", bps=0, bps_rd=0,
                         bps_wr=0, iops=0, iops_rd=0, iops_wr=0)
        port.execute("cont")
    return port.until(b"*")


def check_driver_dma(port):
    function = pci_function(port, "NVMe")
    pci = function.configuration
    base, size = nvme_aperture(port, pci, function.requester)
    require(physical(port, pci + 4, "h")[0] & 0x406 == 0x402, "NVMe PCI command")
    require(physical(port, base + 0x14, "w") == [0]
            and physical(port, base + 0x1c, "w")[0] & 3 == 0, "NVMe still running")
    require(physical(port, base + 0x24, "w", 5) == [0]*5, "NVMe still names old admin queues")

    unit = vtd_aperture(port)
    check_vtd(port, unit, retired=True)
    check_retired_bar(port, function, base, size, unit)
