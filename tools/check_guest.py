"""tools/check_guest.py  |  Check the live guest through COM1 and QEMU.

Compare what the operator can see with independent CPU and device reads.
The two connections are described in docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

import re
import time
from typing import NamedTuple
from uuid import UUID

HELP = ("HELP  TEST FAIL  TEST USER  TEST FAULT  TEST TIMER  STATUS  REGS  MAP\r\n"
        "PEEK address  POKE address byte  (hex, physical scratch in STATUS)\r\n"
        "EXAM address  EXAM name offset  (hex, up to 64 bytes)  PLACE name [address]\r\n"
        "GO address  (hex, scratch, privileged, no return or BREAK)\r\n"
        "CREATE name size  BUFFERS  DROP name  (decimal bytes, K or M)\r\n"
        "PUT name 48 31 C0  (or 4831C0, - for zero bytes)  PEEK name offset\r\n"
        "TEST NVME  TEST DRIVERFAULT  READ block  (decimal, 512 bytes)\r\n"
        "RUN name [input [output [log]]]  (- omits a stream)  REGS  CONT  ABORT  BREAK suspends\r\n"
        "LOAD / SAVE / DUMP name [FRAMES]  (binary COM1)\r\n*")


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def physical(port, address, kind="g", count=1):
    reply = port.hmp(f"xp /{count}{kind}x {address:#x}")
    values = [int(v, 16) for v in re.findall(r"0x[0-9a-f]+", reply)]
    require(len(values) == count, f"Unexpected memory read at {address:#x}: {reply[:100]}")
    return values


def region_range(port, name):
    # HMP reports inclusive ends, sometimes repeated under aliases.
    hits = set(re.findall(r"^\s*([0-9a-f]+)-([0-9a-f]+) .*: " + re.escape(name) + r"\s*$",
                          port.hmp("info mtree"), re.M))
    require(len(hits) == 1, f"Ambiguous or missing {name}")
    start, end = (int(v, 16) for v in hits.pop())
    return start, end - start + 1


class VtdAperture(NamedTuple):
    base: int
    iotlb: int
    fault: int


def vtd_aperture(port):
    """Locate the QEMU remapper and derive its capability-defined offsets."""
    base, size = region_range(port, "intel_iommu")
    require(base and base % 4096 == 0 and 0x40 <= size <= 4096,
            "Invalid VT-d aperture")
    cap, ecap = physical(port, base + 8, count=2)
    # FRO and IRO name 16-byte register pairs. The IOTLB command is
    # the second word of its pair. Accept only one fault record (NFR=0).
    fault = 16 * ((cap >> 24) & 0x3ff)
    iotlb = 16 * ((ecap >> 8) & 0x3ff)
    require((cap >> 40) & 0xff == 0, "Expected one VT-d fault record")
    require(all(0x40 <= offset <= size - 16 for offset in (fault, iotlb))
            and fault != iotlb, "Invalid VT-d register ranges")
    return VtdAperture(base, iotlb + 8, fault)


def check_vtd(port, unit, *, retired=False):
    """Read the active legacy root and check remapper state after the last flush."""
    # These registers have architectural offsets in the fixed header.
    status, = physical(port, unit.base + 0x1c, "w")
    root, = physical(port, unit.base + 0x20)
    require(status == 0xc0000000 and 0 < root < 128 * 1024 * 1024 and root % 4096 == 0,
            "VT-d translation or legacy root is inactive")
    # Bit 63 is the busy indicator. The actual scope in each result
    # must be global (01), since a completed command can still fail.
    for offset, shift in ((0x28, 59), (unit.iotlb, 57)):
        value, = physical(port, unit.base + offset)
        require(not value >> 63 and (value >> shift) & 3 == 1, "Unfinished VT-d invalidation")
    faults, = physical(port, unit.base + 0x34, "w")
    info, = physical(port, unit.base + unit.fault + 8)
    require(not faults and not info >> 63, "VT-d still has a pending fault")
    if retired:
        require(not any(physical(port, root, count=512)), "VT-d root still grants access")
    return root


class PciFunction(NamedTuple):
    requester: int
    configuration: int


def pci_function(port, name):
    # query-pci enumerates the pinned Q35 machine's single segment. Its
    # class field excludes the programming interface, which we read in ECAM.
    vendor, device, pci_class = {
        "NVMe": (0x1b36, 0x0010, 0x010802),
        "VGA": (0x1234, 0x1111, 0x030000),
    }[name]
    buses = port.execute("query-pci")
    require(len(buses) == 1 and buses[0]["bus"] == 0, "Expected Q35 root bus 0")
    devices = buses[0]["devices"]
    require(all(entry["bus"] == 0 and "pci_bridge" not in entry for entry in devices),
            "Expected a flat Q35 PCI topology")
    matches = [entry for entry in devices
               if entry["id"]["vendor"] == vendor and entry["id"]["device"] == device]
    require(len(matches) == 1, f"Missing or ambiguous {name} PCI device")
    entry, = matches
    slot = entry["slot"]
    require(0 < slot < 31 and entry["function"] == 0
            and entry["class_info"]["class"] == pci_class >> 8,
            f"Unsupported {name} PCI function")
    requester_id = slot << 3
    ecam, size = region_range(port, "pcie-mmcfg-mmio")
    offset = requester_id << 12  # 4 KiB of PCI configuration per function
    require(offset + 4096 <= size, f"{name} PCI function outside ECAM")
    config = ecam + offset
    identity, _, class_rev, header = physical(port, config, "w", 4)
    require(identity == device << 16 | vendor and class_rev >> 8 == pci_class
            and not header & 0xff0000,
            f"{name} PCI identity or class differs in ECAM")
    return PciFunction(requester_id, config)


def nvme_requester(port):
    return pci_function(port, "NVMe").requester


def inspect(port, base, pages, scratch, video_bytes=None, *, handoff=False):
    from check_apic import apic_pages

    # Walk the live page tables from the actual CPU state. No guest helper.
    regs = port.hmp("info registers")
    require("CPL=0" in regs, "monitor must be privileged")
    reg = {k: int(v, 16) for k, v in re.findall(
        r"(CR0|CR3|CR4|EFER|RIP|RSP)=([0-9a-f]+)", regs)}
    require(reg["CR0"] & (1 << 16) and reg["EFER"] & (1 << 11), "WP or NX disabled")
    require(not reg["CR4"] & ((1 << 12) | (1 << 7) | (1 << 17)),
            "LA57, PGE or PCIDE enabled")
    ram = set(range(base, base + pages * 4096, 4096))
    mmio = set(apic_pages(port))

    def region(name):
        return region_range(port, name)[0]

    # None means there is no card. Zero means a real card that the HAL
    # must leave unmapped. Get its address from QEMU independently of EFI.
    if video_bytes is not None:
        video, capacity = region_range(port, "vga.vram")
        if not video_bytes:
            require(capacity == 8 * 1024 * 1024, "Wrong negative VGA fixture")
        vga_command, = physical(port, pci_function(port, "VGA").configuration + 4, "h")
        require(vga_command & 6 == 2, "VGA decoding or bus mastering")
        mmio.update(range(video, video + video_bytes, 4096))
        print(f"QMP    VGA at {video:X}, {(video_bytes+4095)//4096} mapped pages, bus mastering off")
    # Start with the CPU's root, not the address reported by STATUS.
    # Each pending tuple carries a table frame, the next group of nine
    # address bits and the virtual prefix reconstructed so far.
    pending = [(reg["CR3"], 39, 0)]
    tables, writable, executable, mapped = set(), set(), set(), set()
    while pending:
        table, shift, prefix = pending.pop()
        require(table in ram and table not in tables, f"Invalid table at {table:X}")
        tables.add(table)
        for i, entry in enumerate(physical(port, table, count=512)):
            if not entry & 1:
                continue
            address = prefix | (i << shift)
            # Strip permission bits, including the top execute-disable bit.
            # A leaf should map the same physical and virtual page on this guest.
            frame = entry & 0xffffffffff000
            require(not entry & 0x84, f"Large or user page at {address:X}")
            if shift > 12:
                pending.append((frame, shift - 9, address))
                continue
            require(address == frame and (frame in ram or frame in mmio), "Unexpected mapping")
            if frame in mmio:
                require(entry & 0x18 == 0x18, f"Device cache flags at {address:X}")
            mapped.add(frame)
            if entry & 2:
                writable.add(frame)
            if not entry & (1 << 63):
                executable.add(frame)
    guards = ram - mapped
    # GO hands over an empty stack. Its first PUSH will use the byte below RSP.
    stack = reg["RSP"] - int(handoff)
    require(len(guards) == 5 and (stack & ~4095) - 4 * 4096 in guards,
            "Missing stack guard")
    require(scratch in (executable if handoff else writable), "Incorrect scratch permissions")
    require(tables | mmio | {stack & ~4095} <= writable and (reg["RIP"] & ~4095) in executable
            and not writable & executable, "Incorrect mapping rights")
    print(f"QMP    ring 0, WP, NX, CR4 LA57/PGE/PCIDE off, {len(tables)} tables, "
          f"{len(guards)} guards, no W+X")

    nvme = region("nvme-bar0")
    pci = pci_function(port, "NVMe").configuration
    command, = physical(port, pci + 4, "h")
    cc, _, csts = physical(port, nvme + 0x14, "w", 3)
    require(not (command & 4 or cc & 1 or csts & 3), "Controller still active")
    print(f"QMP    NVMe CC={cc:X} CSTS={csts:X} PCI command={command:X}, bus mastering off")
    return writable, executable


def check_status(port, ready, status, video_bytes=None):
    require(re.search(r"COM1 IRQs [1-9]\d*", status), "No serial IRQ")
    ecam, size = region_range(port, "pcie-mmcfg-mmio")
    require(size == 256 * 1024 * 1024 and f"PCIe ECAM {ecam:X}  bytes {size:X}\r\n" in status,
            "STATUS does not match QMP PCIe window")
    print(f"QMP    PCIe ECAM {ecam:X}, {size} bytes")
    free, pages, retained = map(int, re.search(
        r"RAM pages 32768  conventional (\d+)  image (\d+)  retained (\d+)", status).groups())
    require(free + pages + retained == 32768 and f"  {free*4} KiB" in ready, "RAM ledger")
    base = int(re.search(r"image ([0-9A-F]+)  map entries", status)[1], 16)
    lo, hi = (int(v, 16) for v in re.search(r"scratch ([0-9A-F]+)-([0-9A-F]+)", status).groups())
    require(hi - lo == 4095, "Unexpected scratch size")
    inspect(port, base, pages, lo, video_bytes)
    return lo, hi


def banner(port):
    ready = port.ready().decode()
    require(re.fullmatch(r"\r\nMEGA-DOS MACHINE MONITOR 0\.1  x86-64  [1-9]\d* KiB conventional"
                         r"\r\n4 KiB scratch  COM1  BREAK armed\r\n\*", ready), repr(ready))
    print(ready, f"  ({time.monotonic()-port.started:.3f} s from QEMU launch)")
    return ready


def boot_record(port, ready, status, help_reply, memory_map):
    # Preserve the observed command replies and hardware ranges while
    # the guest is still running. The serial test deliberately resets it.
    return dict(prompt=ready, status=status, help=help_reply, map=memory_map,
                ecam=region_range(port, "pcie-mmcfg-mmio"),
                nvme=region_range(port, "nvme-bar0"))


def check(port, output):
    from check_apic import apic_pages, check_routes

    ready = banner(port)

    def exchange(command, expected=None):
        print("host   ", repr(command))
        before = time.monotonic()
        result = port.line(command.encode()).decode()
        elapsed = (time.monotonic() - before) * 1000
        print(result if len(result) < 512 else f"{len(result)} bytes, saved to {output}",
              f"  ({elapsed:.2f} ms)")
        if expected is not None:
            require(result == expected, f"{command!r} expected {expected!r}, got {result!r}")
        return result

    help_reply = exchange("HELP", HELP)
    exchange("TEST FAIL", "FAIL  expected test failure\r\n*")
    exchange("HELP", HELP)
    status = exchange("STATUS")
    lo, hi = check_status(port, ready, status)
    registers = exchange("regs")
    require(registers.startswith("Monitor  CS 8  RSP "), "Register access")
    sample = re.search(r"CPUID EDX ([0-9A-F]+)  extended ([0-9A-F]+)  physical bits (\d+)  line bytes (\d+)", registers)
    require(sample and int(sample[1], 16) & 0x4090a60 == 0x4090a60
            and int(sample[2], 16) & 0x20100800 == 0x20100800
            and 32 <= int(sample[3]) <= 52 and int(sample[4]) == 64,
            "Missing reference CPU features, physical width or cache-line evidence")
    boot = exchange("MAP")
    disk, device, file, header, *regions = boot[:-3].split("\r\n")
    require(disk.endswith(UUID("220ca03b-e151-46ab-9a6b-9a2f752d2d99").bytes_le.hex().upper())
            and UUID("621face0-e982-46fa-8695-06b32c278c5d").bytes_le.hex().upper() in device
            and r"\EFI\BOOT\BOOTX64.EFI".encode("utf-16le").hex().upper() in file, "Boot path")
    require(f"map entries {len(regions)}\r\n" in status and header.startswith("UEFI type"),
            "Truncated memory map")
    check_routes(port, keyboard=False, memory_map=boot)
    serial = boot_record(port, ready, status, help_reply, boot)
    output.write_bytes((status + "\r\n" + boot).encode())
    for address in (lo, hi):
        exchange(f"peek {address:x}", f"Physical {address:X}  00\r\n*")
        exchange(f"poke {address:x} a5", f"Physical {address:X}  A5\r\n*")
        exchange(f"peek {address:x}", f"Physical {address:X}  A5\r\n*")
        require(physical(port, address, "b") == [0xa5], "RAM write missing")
    for address in (lo - 1, hi + 1, *apic_pages(port)):
        exchange(f"POKE {address:X} 20", "Outside physical scratch. See STATUS\r\n*")
    exchange(f"POKE {lo:X} 100", "Expected hexadecimal address and byte\r\n*")
    exchange(f"PEEK 10000000000{lo:06X}", "Expected hexadecimal address and byte\r\n*")
    exchange("run demo", "RUN refused No such buffer\r\n*")
    exchange("H\0ELP", "Invalid command line\r\n*")
    exchange(" " * 80 + "HELP", "Invalid command line\r\n*")
    exchange("helx\bp", HELP)
    print("host    BREAK during a partial line")
    port.write(b"TE")
    time.sleep(0.02)
    serial["break"] = port.send_break().decode()
    require(serial["break"] == "BREAK\r\n*", "No guest BREAK")
    exchange("ST FAIL", "Unknown command or arguments. Try HELP\r\n*")
    exchange("help", HELP)
    # A hardware entry on an independent emergency stack must actually
    # reach the stop path, even after the firmware mapping has gone away.
    port.execute("inject-nmi")
    stop = b"\r\nSTOP  processor exception\r\n"
    require(port.until(stop) == stop and port.proc.wait(timeout=5) == 0, "Emergency stop failed")
    print("QMP    injected NMI, guest reported processor exception and reset")
    return serial
