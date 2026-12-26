"""tools/check_storage.py  |  Exercise the ring 3 NVMe driver over COM1.

Use the disposable Q35 disks for identity, read and media-replacement
checks. See ../driver/docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from pathlib import Path
from struct import pack_into, unpack_from
import tempfile
from zlib import crc32

from artifacts import upload
from check_guest import require
from check_driver_dma import check_live_binding, check_driver_dma
from disk import ESP_TYPE
from program import EXIT, executable


def check_retired_bar(port):
    # MOV RAX,[0x40200000] reads the driver's read-only NVMe CAP register.
    # If RUN inherits the mapping, exit 42 without writing to the device.
    # Page fault error 4 means a user read hit a non-present page.
    require(port.line(b"CREATE PROBE 4K") == b"OK\r\n*", "Create BAR probe")
    upload(port, "PROBE", executable(bytes.fromhex("48 8b 04 25 00 00 20 40") + EXIT))
    reply = port.line(b"RUN PROBE")
    require(reply == b"Running\r\nUser CS 33  fault 14  error 4  address 40200000\r\n*",
            f"Expected unmapped driver registers after retirement: {reply!r}")
    check_driver_dma(port)
    require(port.line(b"DROP PROBE") == b"OK\r\n*", "BAR probe still pinned")
    print("RUN    ordinary program denied the retired NVMe register mapping")


def check_driver(port, *, serial="MD0001", nsid=1, blocks=135168):
    identity = f"NVMe {serial} NS {nsid} blocks {blocks} bytes 512".encode("ascii")
    # Timer vector 80 interrupted the driver before it could exit.
    # A driver stop must neither invent an exit code nor offer CONT.
    reply = check_live_binding(port, interrupt=True)
    check_driver_dma(port)
    require(reply == b"Driver failed  vector 80\r\n*", f"Interrupted driver: {reply!r}")
    require(port.line(b"CONT") == b"No suspended process\r\n*", "Resumed a retired driver")
    print("Driver BREAK retired DMA without an exit code or continuation")
    check_retired_bar(port)
    for command, expected in ((b"TEST NVME", identity),
                              (b"TEST DRIVERFAULT", b"Driver fault 40204000"),
                              (b"TEST NVME", identity)):
        reply = check_live_binding(port) if command == b"TEST DRIVERFAULT" else port.line(command)
        suffix = b"  CS 33  controller stopped\r\n*" if command == b"TEST DRIVERFAULT" else b"  CS 33\r\n*"
        require(reply == expected + suffix, f"Driver leaked an unexpected result: {reply!r}")
        check_driver_dma(port)
        print(reply.decode().strip())


def fixture_esp(disk):
    # Read the generated host fixture, independently of what the guest
    # reports. GPT gives the entry table location and the fixed-size records.
    table, count, size = unpack_from("<QII", disk, 512 + 72)
    esp, = [offset for offset in range(table * 512, table * 512 + count * size, size)
            if disk[offset:offset + 16] == ESP_TYPE]
    return esp


def check_read(port, disk):
    # Use known nonempty sectors with different contents. The backup
    # header also proves that the last legal block can be requested.
    blocks = len(disk) // 512
    first, = unpack_from("<Q", disk, fixture_esp(disk) + 32)
    for lba in (0, 1, first, blocks - 1):
        sector = disk[lba * 512:(lba + 1) * 512]
        rows = [sector[i:i + 32].hex().upper() for i in range(0, 512, 32)]
        expected = f"READ {lba} OK 512 bytes\r\n" + "\r\n".join(rows) + "\r\n"
        before = statistics(port)
        reply = (check_live_binding(port, read=True) if lba == 1
                 else port.line(f"READ {lba}".encode()))
        require(expected.encode() + b"*" == reply,
                f"Guest bytes differ from the fixture at LBA {lba}")
        # One primary header, the 32-sector array in four 8-sector reads,
        # and the requested sector. For LBA 1 the last read is intentional.
        require(statistics(port) - before == 34 * 512,
                f"Unexpected media read size for LBA {lba}")
        check_driver_dma(port)
        print(f"READ   LBA {lba}, all 512 bytes match the host")
    before = statistics(port)
    require(b"READ out of range" in port.line(f"READ {blocks}".encode()),
            "Accepted a block beyond the namespace")
    require(statistics(port) == before, "Out-of-range request touched media")
    check_driver_dma(port)


def statistics(port):
    # Ask the front end, above the disposable snapshot. Checking only
    # the underlying file would miss writes landing in the overlay.
    block, = [d["stats"] for d in port.execute("query-blockstats") if d.get("device") == "d"]
    require(all(block[key] == 0 for key in ("wr_operations", "wr_bytes", "unmap_operations",
                                           "unmap_bytes", "failed_wr_operations")),
            "Unexpected media modification attempt")
    return block["rd_bytes"]


def check_mismatch(port, disk, replacement):
    """Keep the running guest, controller and namespace while changing the media."""
    esp = fixture_esp(disk)
    first, = unpack_from("<Q", disk, esp + 32)
    with tempfile.TemporaryDirectory() as work:
        # Put a fresh, empty overlay over the disposable disk. QMP
        # can now replace its backing with either read-only fixture.
        overlay = str(Path(work) / "test.qcow2")
        port.execute("blockdev-snapshot-sync", **{"device": "d", "snapshot-file": overlay,
                     "snapshot-node-name": "switch", "format": "qcow2"})
        node, = [n for n in port.execute("query-named-block-nodes")
                 if n["drv"] == "file" and n["file"] == overlay]
        other = bytearray(disk)
        if replacement == "disk-guid":
            for start in (512, len(other) - 512):
                other[start + 56] ^= 1
                pack_into("<I", other, start + 16, 0)
                pack_into("<I", other, start + 16, crc32(other[start:start + 92]))
        else:
            # Change the name in the primary entry. Both GUIDs and
            # the geometry still match, but the array CRC is stale.
            other[esp + 56] ^= 1
        path = Path(work) / f"{replacement}.raw"
        path.write_bytes(other)
        port.execute("blockdev-add", **{"node-name": replacement, "driver": "raw",
                     "read-only": True, "file": {"driver": "file", "filename": str(path)}})
        port.execute("blockdev-reopen", options=[{"node-name": "switch", "driver": "qcow2",
                     "file": node["node-name"], "backing": replacement}])
        before = statistics(port)
        result = port.line(f"READ {first}".encode())
        # QEMU can announce this host-side format on stdio. Only allow
        # the notice naming this specific overlay, before the guest reply.
        if result.startswith(f"Formatting '{overlay}', fmt=qcow2 ".encode()):
            result = result.partition(b"\n")[2]
        guid = 512 + 56  # Disk GUID in the primary header at LBA 1.
        detail = (b"disk GUID byte 0 expected " + f"{disk[guid]:02X} observed {other[guid]:02X}".encode()
                  if replacement == "disk-guid" else b"invalid primary GPT")
        require(result == b"READ refused Boot identity mismatch  " + detail + b"\r\n*",
                f"Unexpected result for {replacement}: {result[:80]!r}")
        require(statistics(port) > before and path.read_bytes() == other,
                "Backing disk changed or the driver did not read it")
        check_driver_dma(port)
        print(f"READ   replacement with changed {replacement} refused, no writes or discards")
