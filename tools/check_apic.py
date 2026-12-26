"""tools/check_apic.py  |  Observe the Q35 interrupt and legacy resources through QMP.

Compare firmware data read from physical RAM with QEMU's active interrupt
state. The observer never writes an interrupt selector or touches guest I/O.
See ../hal/docs/README.md for the firmware and GO boundaries.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from pathlib import Path
import re
import tempfile
import time

from check_guest import region_range, require

RAM_BYTES = 128 * 1024 * 1024
PAGE = 4096
MASKED = 1 << 16
TIMER_VECTOR = 0x50
# Delivery status and remote IRR are observations owned by the controller.
ROUTE_BITS = 0x1afff


def apic_pages(port):
    ioapic, io_bytes = region_range(port, "ioapic")
    # QEMU's APIC MSI decoder begins at the local APIC page on pinned Q35.
    lapic, msi_bytes = region_range(port, "apic-msi")
    require(io_bytes == PAGE and msi_bytes >= PAGE and ioapic != lapic
            and all(base >= RAM_BYTES and base % PAGE == 0 for base in (ioapic, lapic)),
            "Invalid APIC apertures")
    return lapic, ioapic


def _acpi_tables(port, memory_map):
    # The saved UEFI map narrows the scan to reclaim and NVS ranges. When
    # the test has not sent MAP, use the fixture's single RAM bank.
    if memory_map is None:
        ranges = [(0, RAM_BYTES)]
    else:
        ranges = [(int(base, 16), int(pages, 16) * PAGE)
                  for base, pages in re.findall(r"^(?:9|A)  ([0-9A-F]+)  ([0-9A-F]+)  [0-9A-F]+\r?$",
                                                memory_map, re.M)]
        require(ranges and sum(size for _, size in ranges) <= 8 * 1024 * 1024
                and all(base % PAGE == 0 and 0 < size <= RAM_BYTES - base for base, size in ranges),
                "Invalid retained ACPI ranges in MAP")

    minimum = {b"APIC": 44, b"FACP": 129}  # MADT fixed fields; FADT through reset value.
    tables = {tag: {} for tag in minimum}
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / "ram"
        for base, size in ranges:
            port.execute("pmemsave", val=base, size=size, filename=str(path))
            data = path.read_bytes()
            require(len(data) == size, "Short physical RAM snapshot")
            for tag, shortest in minimum.items():
                offset = data.find(tag)
                while offset >= 0:
                    length = int.from_bytes(data[offset + 4:offset + 8], "little")
                    if shortest <= length <= min(65536, size - offset):
                        table = data[offset:offset + length]
                        if sum(table) % 256 == 0:
                            tables[tag][base + offset] = table
                    offset = data.find(tag, offset + 4)
    for tag, matches in tables.items():
        require(len(matches) == 1, f"Expected one checksummed {tag.decode()} in physical RAM")
    return tuple(next(iter(tables[tag].values())) for tag in (b"APIC", b"FACP"))


def _entries(table):
    offset = 44  # SDT header, local APIC address and MADT flags.
    while offset < len(table):
        require(len(table) - offset >= 2, "Truncated MADT entry")
        kind, length = table[offset:offset + 2]
        require(2 <= length <= len(table) - offset, "Invalid MADT entry length")
        yield kind, table[offset:offset + length]
        offset += length


def _u32(data, offset):
    return int.from_bytes(data[offset:offset + 4], "little")


def _check_legacy(port, fadt, keyboard_present):
    regions = port.io_regions()
    # FADT boot architecture flags (109–110) bit 1 advertises i8042.
    # It is independent of whether the guest enables the keyboard route.
    require(fadt[8] >= 2, "Firmware FADT lacks boot architecture and reset evidence")
    advertised = bool(fadt[109] & 2)
    data = regions.get("i8042-data", [])
    command = regions.get("i8042-cmd", [])
    expected = ([(0x60, 0x60)], [(0x64, 0x64)]) if advertised else ([], [])
    require((data, command) == expected and advertised == keyboard_present,
            f"FADT i8042 flag {advertised} disagrees with expected presence {keyboard_present} "
            f"or live I/O ports {(data, command)!r}")

    # RESET_REG_SUP (flags bit 10) gives meaning to the GAS and reset byte.
    # Legacy FADT leaves access size unspecified; explicit byte is also valid.
    reset_port = int.from_bytes(fadt[120:128], "little")
    require(_u32(fadt, 112) & (1 << 10) and fadt[116:119] == bytes((1, 8, 0))
            and fadt[119] in (0, 1) and (reset_port, fadt[128]) == (0xcf9, 0x0f)
            and regions.get("lpc-reset-control") == [(reset_port, reset_port)],
            "FADT reset does not agree with the Q35 byte register at CF9")
    print(f"QMP    FADT i8042 {'present' if advertised else 'absent'}, reset CF9 byte 0F")


def _signal(flags):
    # ACPI's explicit high/edge encodings and ISA's conforming encodings
    # leave the corresponding redirection bit clear.
    polarity, trigger = flags & 3, flags >> 2
    require(polarity in (0, 1, 3) and trigger in (0, 1, 3), "Invalid MADT signal")
    return (int(polarity == 3) << 13) | (int(trigger == 3) << 15)


def _firmware_routes(table, lapic, ioapic, keyboard, pins):
    cpus, controllers, overrides, nmis, bases = [], [], {}, [], []
    lengths = {0: 8, 1: 12, 2: 10, 4: 6, 5: 12}
    for kind, entry in _entries(table):
        if kind in lengths:
            require(len(entry) == lengths[kind], "Wrong MADT entry length")
        if kind == 0 and _u32(entry, 4) & 1:
            cpus.append((entry[2], entry[3]))
        elif kind == 1:
            controllers.append((entry[2], _u32(entry, 4), _u32(entry, 8)))
        elif kind == 2:
            require(entry[2] == 0 and entry[3] not in overrides, "Invalid ISA override")
            overrides[entry[3]] = (_u32(entry, 4), int.from_bytes(entry[8:10], "little"))
        elif kind == 4:
            nmis.append((entry[2], entry[5], int.from_bytes(entry[3:5], "little")))
        elif kind == 5:
            bases.append(int.from_bytes(entry[4:12], "little"))

    require(len(cpus) == len(controllers) == 1 and len(bases) <= 1,
            "Expected one MADT CPU and one I/O APIC")
    processor, destination = cpus[0]
    io_id, io_base, gsi_base = controllers[0]
    require((bases or [_u32(table, 36)])[0] == lapic and io_base == ioapic,
            "MADT APIC bases differ from QEMU apertures")
    local = [(lint, flags) for owner, lint, flags in nmis if owner in (processor, 0xff)]
    require(len(local) == 1 and local[0][0] in (0, 1), "Expected one MADT local NMI")
    lint, flags = local[0]

    expected = {}
    inputs = [(4, 0x44)]
    if keyboard:
        inputs.append((1, 0x41))
    for line, vector in inputs:
        gsi, signal = overrides.get(line, (line, 0))
        pin = gsi - gsi_base
        require(pin in pins and pin not in expected, "Invalid MADT console pin")
        expected[pin] = destination << 56 | _signal(signal) | vector
    return io_id, expected, lint, (4 << 8) | _signal(flags)


def _pic(port):
    report = port.hmp("info pic")
    io_ids = re.findall(r"^ioapic\d+: .*\bid=0x([0-9a-f]+)\b", report, re.M)
    rows = re.findall(r"^\s+pin\s+(\d+)\s+0x([0-9a-f]+)\s", report, re.M)
    pins = {int(pin): int(value, 16) for pin, value in rows}
    require(len(io_ids) == 1 and pins and len(rows) == len(pins)
            and sorted(pins) == list(range(len(pins))), "Incomplete QEMU I/O APIC state")
    pics = re.findall(r"^pic(\d+): .*\bimr=([0-9a-f]+)\b", report, re.M)
    require(sorted(pics) == [("0", "ff"), ("1", "ff")], "Legacy PIC lines still enabled")
    return int(io_ids[0], 16), pins


def _lapic(port):
    report = port.hmp("info lapic")
    lvt = {name: int(value, 16) for name, value in
           re.findall(r"^(LVT\w+)\s+0x([0-9a-f]+)\b", report, re.M)}
    counts = re.search(r"^Timer\s+DCR=0x[0-9a-f]+ \(divide by (\d+)\)"
                       r" initial_count = (\d+) current_count = (\d+)\b", report, re.M)
    require({"LVTT", "LVT0", "LVT1", "LVTPC", "LVTERR", "LVTTHMR"} <= lvt.keys() and counts,
            "Incomplete QEMU local APIC state")
    return report, lvt, tuple(map(int, counts.groups()))


def check_timer_idle(port, *, handoff=False):
    report, lvt, (_, initial, current) = _lapic(port)
    require(lvt["LVTT"] & MASKED and initial == current == 0,
            f"APIC timer still running: {report}")
    require(re.search(r"^ISR\s+\(none\)\r?$", report, re.M)
            and re.search(r"^IRR\s+\(none\)\r?$", report, re.M),
            f"Local APIC has an in-service or pending vector: {report}")
    if handoff:
        require(all(value & MASKED for value in lvt.values()),
                f"Local APIC route still enabled after GO: {report}")
    return report, lvt


def check_timer_running(port):
    # The spinner stays live across slices, so a sample can fall between
    # slices. Give QMP a chance to observe the countdown in user mode.
    deadline = time.monotonic() + 3
    while True:
        report, lvt, (divide, initial, current) = _lapic(port)
        if (lvt["LVTT"] == TIMER_VECTOR and (divide, initial) == (16, 250000)
                and 0 < current <= initial):
            print("QMP    one-shot APIC timer active, divide 16, vector 50")
            return
        if time.monotonic() >= deadline:
            raise RuntimeError(f"No active one-shot APIC timer during spinner: {report}")
        time.sleep(0.001)


def check_routes(port, *, keyboard, memory_map=None, keyboard_present=True):
    madt, fadt = _acpi_tables(port, memory_map)
    _check_legacy(port, fadt, keyboard_present)
    lapic, ioapic = apic_pages(port)
    live_id, pins = _pic(port)
    io_id, routes, lint, nmi = _firmware_routes(madt, lapic, ioapic, keyboard, pins)
    route_bits = (0xff << 56) | ROUTE_BITS
    active = {pin: value & route_bits for pin, value in pins.items() if not value & MASKED}
    require(live_id == io_id and active == routes,
            f"I/O APIC differs from MADT console routes: {active!r} versus {routes!r}")
    report, lvt = check_timer_idle(port)
    spiv = re.search(r"^SPIV\s+0x([0-9a-f]+)\b", report, re.M)
    require(spiv and int(spiv[1], 16) & 0x1ff == 0x1ff, "Local APIC is not enabled for this IDT")
    require(lvt[f"LVT{lint}"] & ROUTE_BITS == nmi and lvt[f"LVT{1-lint}"] & MASKED,
            "Local APIC NMI route differs from MADT")
    print(f"QMP    MADT local APIC {lapic:X}, I/O APIC {ioapic:X}, "
          f"console pins {sorted(routes)}, NMI LINT{lint}")


def check_handoff(port):
    _, pins = _pic(port)
    require(all(value & MASKED for value in pins.values()), "I/O APIC pin still enabled after GO")
    check_timer_idle(port, handoff=True)
    print("QMP    GO left I/O and local APIC routes masked and timer stopped")
