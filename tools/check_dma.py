"""tools/check_dma.py  |  Cross-check the guest's DMA evidence on Q35.

Use separate observations from the COM1 transcript, physical memory and
the pinned QEMU trace. All boots use a private snapshot. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

import re

from check_guest import (banner, check_status, check_vtd, nvme_requester, physical,
                         require, vtd_aperture)
from check_screen import compare, video_bytes

PAGE = 4096
TAKEOVER_EVENTS = ("vtd_dmar_enable", "vtd_dmar_fault", "vtd_iotlb_page_update",
                   "vtd_reg_write", "pci_nvme_mmio_stopped")
EVENTS = (*TAKEOVER_EVENTS, "pci_nvme_identify_ctrl", "pci_nvme_enqueue_req_completion")


def check_memory(port, status):
    unit = vtd_aperture(port)
    require(f"VT-d unit {unit.base:X}  IOTLB {unit.iotlb:X}  fault {unit.fault:X}\r\nVT-d root "
            in status, "STATUS does not match QMP VT-d aperture")

    # Require two valid write faults (reason 05) for the QMP requester.
    # The PASID field is unused on this legacy path, so ignore its value.
    match = re.search(
        r"VT-d root ([0-9A-F]+)  requester ([0-9A-F]+)  RAM mappings cleared\r\n"
        r"Identify MD0001  allowed write ([0-9A-F]+)\r\n"
        r"Outside buffer ([0-9A-F]+)  fault ([0-9A-F]+)  4 KiB intact\r\n"
        r"After revoke   ([0-9A-F]+)  fault ([0-9A-F]+)  4 KiB intact\r\n", status)
    require(match, "Missing DMA records")
    root, reported, answer, guard, first, revoked, last = (int(v, 16) for v in match.groups())
    sid = nvme_requester(port)
    require(reported == sid, f"STATUS requester {reported:#x} differs from QMP {sid:#x}")
    require(answer == revoked and guard == answer + PAGE, "Wrong protected page")
    for record in first, last:
        require(record & 0xc00000ff8000ffff == 0x8000000500000000 | sid, "Wrong write fault")
    base = int(re.search(r"image ([0-9A-F]+)  map entries", status)[1], 16)
    end = base + PAGE * int(re.search(r"image (\d+)  retained", status)[1])
    require(all(base <= p < end and not p % PAGE for p in (root, answer - 2*PAGE, guard)),
            "DMA pages outside the image")

    # Observe hardware after teardown. An enabled unit with an empty
    # root admits no RAM transfers. Both invalidations must have completed.
    require(check_vtd(port, unit, retired=True) == root, "STATUS root differs from VT-d root")
    # Read the retired admin queues. Each submission must request
    # Identify Controller and point at exactly the page under test.
    submissions = physical(port, answer - 2*PAGE, "w", 3*16)
    completions = physical(port, answer - PAGE, "w", 3*4)
    for slot, destination in enumerate((answer, guard, answer)):
        cid = slot + 1
        expected = [0]*16
        expected[0], expected[6], expected[10] = cid << 16 | 6, destination, 1
        require(submissions[16*slot:16*cid] == expected, f"Bad Identify command {cid}")
        head, result = completions[4*slot+2:4*cid]
        require(head == cid and result & 0x1ffff == 0x10000 | cid, f"Bad completion {cid}")
        if not slot:
            require(result >> 17 == 0, "Authorized Identify failed")

    # Independently inspect all 8192 protected bytes, including the end
    # of each page. A matching first word alone would miss partial DMA.
    for page, marker in ((guard, 0xa5), (answer, 0x5a)):
        word = int.from_bytes(bytes([marker])*8, "little")
        require(physical(port, page, count=512) == [word]*512, f"DMA changed {page:X}")
    print(f"QMP    VT-d {unit.base:X}, IOTLB {unit.iotlb:X}, fault {unit.fault:X}, "
          "root empty, invalidations complete, 8192 marker bytes intact")
    return answer, unit


def check_trace(log, answer, requester, unit):
    # OVMF also issues Identify. Start where native code enables VT-d.
    before, enabled, native = log.partition("vtd_dmar_enable enable 1")
    invalidate = f"vtd_reg_write addr {unit.iotlb:#x} size 0x8 value 0x9003000000000000"
    _, stopped, after_stop = before.rpartition("pci_nvme_mmio_stopped")
    require(enabled and stopped and invalidate in after_stop
            and "vtd_dmar_enable" not in native, "Missing takeover or translation disabled")
    # Observe which translations the remapper actually used. In this
    # fixture the two preceding pages hold the admin queues, in order.
    translations = set()
    for line in native.splitlines():
        if not line.startswith("vtd_iotlb_page_update "):
            continue
        event = re.fullmatch(r"vtd_iotlb_page_update IOTLB page update sid (0x[0-9a-f]+)"
                             r" iova (0x[0-9a-f]+) slpte (0x[0-9a-f]+) domain (0x[0-9a-f]+)", line)
        require(event, f"Unexpected translation {line}")
        sid, addr, entry, domain = (int(v, 16) for v in event.groups())
        require(sid == requester and domain == 1, "Unexpected requester or domain")
        translations.add((addr & -PAGE, entry))
    sq, cq = answer - 2*PAGE, answer - PAGE
    require(translations == {(sq, sq | 1), (cq, cq | 2), (answer, answer | 2)},
            f"Unexpected device translations {translations}")

    # A blocked page can generate many smaller faulting writes. Group
    # them by command, checking every source, operation and destination.
    commands = native.split("pci_nvme_identify_ctrl")
    require(len(commands) == 4 and "vtd_dmar_fault" not in commands[0], "Expected three Identifies")
    clear = f"vtd_reg_write addr {unit.fault + 8:#x} size 0x8 value 0x8000000000000000"
    for cid, expected in enumerate((None, answer + PAGE, answer), 1):
        command = commands[cid]
        faults = [line for line in command.splitlines() if "vtd_dmar_fault" in line]
        require(bool(faults) == (expected is not None), f"Unexpected fault count on command {cid}")
        for line in faults:
            event = re.fullmatch(r"vtd_dmar_fault sid (0x[0-9a-f]+) fault 5"
                                 r" addr (0x[0-9a-f]+) write 1", line)
            require(event and int(event[1], 16) == requester and int(event[2], 16) & -PAGE == expected,
                    f"Unexpected fault {line}")
        completion = f"pci_nvme_enqueue_req_completion cid {cid} cqid 0 "
        require(command.count(completion) == 1, f"Missing admin completion {cid}")
        attempted, after = command.split(completion)
        require("vtd_dmar_fault" not in after, f"Fault after admin completion {cid}")
        require(clear not in attempted and after.count(clear) == int(expected is not None),
                f"Unexpected fault acknowledgement for command {cid}")
        if cid == 2:
            require(invalidate in after.partition(clear)[2], "No drain between denial and retry")
        if cid == 3:
            require(invalidate in after.partition(clear)[2].partition("pci_nvme_mmio_stopped")[2],
                    "No final invalidation after fault acknowledgement and controller stop")
    print(f"Trace  {requester >> 8:02x}:{requester >> 3 & 31:02x}.{requester & 7} domain 1, "
          "SQ read, CQ write, Identify allowed / denied / revoked")


def check_dma(guest, base, vga, directory, banner_prefix):
    print("\nQ35 DMA isolation")
    trace = directory / "dma.trace"
    options = [*vga, "-D", str(trace)]
    for event in EVENTS:
        options.extend(["-trace", event])
    with guest(*base, extra=options) as port:
        ready = banner(port)
        status = port.line(b"STATUS").decode()
        print(status)
        check_status(port, ready, status, video_bytes(port))
        sid = nvme_requester(port)
        answer, unit = check_memory(port, status)
        compare(port, directory / "dma.png", ready + "STATUS\r\n" + status)
        require(port.line(b"RUN DEMO") == b"RUN refused No such buffer\r\n*",
                "DMA alone must never authorize a missing program")
    check_trace(trace.read_text(), answer, sid, unit)

    # Boot the exact same disk. The last case goes past VT-d setup,
    # then fails the first command's identity check. None may prompt.
    for options, reason in (
        (dict(iommu=None), "VT-d missing or unsupported"),
        (dict(iommu="intel-iommu,dma-drain=off"), "VT-d capabilities"),
        (dict(iommu="intel-iommu,dma-translation=off"), "VT-d capabilities"),
        (dict(iommu="intel-iommu,device-iotlb=on"), "VT-d routing"),
        (dict(iommu="intel-iommu,x-scalable-mode=on"), "VT-d capabilities"),
        (dict(nvme_serial="MD0002"), "DMA allowed write"),
    ):
        with guest(*base, **options) as port:
            output, _ = port.proc.communicate(timeout=30)
            require(port.proc.returncode == 0 and banner_prefix not in output and b"\r\n*" not in output
                    and output.endswith(f"\r\nSTOP  {reason}\r\n".encode()),
                    f"Expected refusal for {options}, got {output[-128:]!r}")
        print(f"STOP   {options} -> {reason}, reset before prompt")
