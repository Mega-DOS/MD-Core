"""tools/check_driver_dma.py  |  Read Q35 hardware after the driver exits.

Use QMP after either a normal return or a user exception on the pinned
single-controller fixture. See hal/docs/driver-dma.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

import re

from check_guest import physical, require


def check_driver_dma(port):
    tree = port.hmp("info mtree")

    def region(name):
        starts = set(re.findall(r"^\s*([0-9a-f]+)-[0-9a-f]+ .*: " + name + r"\s*$", tree, re.M))
        require(len(starts) == 1, f"Missing or ambiguous {name}")
        return int(starts.pop(), 16)

    pci = region("pcie-mmcfg-mmio") + (1 << 15)  # bus 0, device 1, function 0
    base = region("nvme-bar0")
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
