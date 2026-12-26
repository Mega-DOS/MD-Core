"""tools/check_driver_dma.py  |  Inspect live and retired Q35 driver mappings.

Use QMP before a deliberate fault and after each return to the monitor.
See ../hal/docs/driver-dma.md for the single-controller fixture.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

import re
import time

from check_guest import pci_function, physical, region_range, nvme_requester, require


def check_admin_binding(port, *, interrupt=False):
    """Freeze the running fault fixture and walk the two hardware views."""
    sid = nvme_requester(port)
    port.write(b"TEST DRIVERFAULT\r\n")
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
        # roots. Both should lead to the same three physical DMA pages.
        root = int(re.search(r"CR3=([0-9a-f]+)", regs)[1], 16)
        for slot in (0, 1, 1):
            root = descend(root, slot)
        cpu = physical(port, root, count=512)
        unit, = physical(port, 0xfed90020)
        root_entries = physical(port, unit, count=512)
        # Legacy root entries index the bus; each context table indexes
        # the requester within that bus. Entries in both tables are 16 bytes.
        require(root_entries[0] & 1 and not any(root_entries[1:]),
                "Expected a VT-d root entry for bus 0 only")
        contexts = physical(port, root_entries[0] & 0xffffffffff000, count=512)
        require([i for i, entry in enumerate(contexts[::2]) if entry & 1] == [sid],
                "Expected only the NVMe requester in the live VT-d context table")
        require(contexts[2 * sid] & 0xfff == 1 and contexts[2 * sid + 1] == 0x101,
                "Wrong VT-d context type, depth or domain")
        unit = contexts[2 * sid] & 0xffffffffff000
        for slot in (0, 256):
            unit = descend(unit, slot)
        dma = physical(port, unit, count=512)
        require([i for i, p in enumerate(cpu) if p] == [0, 1, 2, 3, 6, 7],
                "CPU can reach extra pages during Identify")
        require([i for i, p in enumerate(dma) if p] == [0, 1, 4],
                "Device can reach extra pages during Identify")
        for index, rights in ((0, 1), (1, 2), (4, 2)):
            page = cpu[2 + index]
            require(page & 7 == (7 if rights == 1 else 5) and page >> 63,
                    "Wrong CPU permissions for a queue or answer")
            require(dma[index] == (page & 0xffffffffff000) | rights, "DMA mapping or rights")
        print(f"QMP    live requester {sid:X} grants only admin queues and answer for DMA")
        if interrupt:
            # Queue BREAK while paused in ring 3 with the binding live.
            # The next timer tick should stop the driver before its fault.
            port.execute("chardev-send-break", id="com1")
    finally:
        port.execute("cont")
    return port.until(b"*")


def check_driver_dma(port):
    pci = pci_function(port, "NVMe").configuration
    base, _ = region_range(port, "nvme-bar0")
    require(physical(port, pci + 4, "h")[0] & 0x406 == 0x402, "NVMe PCI command")
    require(physical(port, pci + 0x40, "w")[0] & 0x800000ff == 0x11, "NVMe MSI-X enabled")
    require(physical(port, base + 0x14, "w") == [0]
            and physical(port, base + 0x1c, "w")[0] & 3 == 0, "NVMe still running")
    require(physical(port, base + 0x24, "w", 5) == [0]*5, "NVMe still names old admin queues")

    unit = 0xfed90000
    root, = physical(port, unit + 0x20)
    require(physical(port, unit + 0x1c, "w") == [0xc0000000]
            and 0 < root < 128*1024*1024 and root % 4096 == 0
            and physical(port, root, count=512) == [0]*512, "VT-d root still grants access")
    for offset, shift in ((0x28, 59), (0xf8, 57)):
        value, = physical(port, unit + offset)
        require(not value >> 63 and (value >> shift) & 3 == 1, "Unfinished invalidation")
    require(physical(port, unit + 0x34, "w") == [0], "VT-d still has a pending fault")
