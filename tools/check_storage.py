"""tools/check_storage.py  |  Exercise the ring 3 NVMe driver over COM1.

Use only the disposable Q35 disk. See ../driver/docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from artifacts import upload
from check_guest import require
from check_driver_dma import check_live_binding, check_driver_dma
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


def check_driver(port):
    identity = b"NVMe MD0001 NS 1 blocks 135168 bytes 512"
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


def check_read(port, disk):
    # Use two known nonempty sectors with different contents. The backup
    # header also proves that the last legal block can be requested.
    blocks = len(disk) // 512
    for lba in (1, 2048, blocks - 1):
        sector = disk[lba * 512:(lba + 1) * 512]
        rows = [sector[i:i + 32].hex().upper() for i in range(0, 512, 32)]
        expected = f"READ {lba} OK 512 bytes\r\n" + "\r\n".join(rows) + "\r\n"
        before = statistics(port)
        reply = (check_live_binding(port, read=True) if lba == 1
                 else port.line(f"READ {lba}".encode()))
        require(expected.encode() + b"*" == reply,
                f"Guest bytes differ from the fixture at LBA {lba}")
        require(statistics(port) - before == 3 * 512, "Expected three native reads")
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


def check_mismatch(port, disk):
    """Keep the running guest, controller and namespace. Change the disk GUID."""
    from pathlib import Path
    from struct import pack_into
    import tempfile
    from zlib import crc32

    other = bytearray(disk)
    for start in (512, len(other) - 512):
        other[start + 56] ^= 1
        pack_into("<I", other, start + 16, 0)
        pack_into("<I", other, start + 16, crc32(other[start:start + 92]))
    with tempfile.TemporaryDirectory() as work:
        path = Path(work) / "other.raw"
        path.write_bytes(other)
        # Put a fresh, empty overlay over the disposable disk. QMP
        # can now replace its backing with a different read-only file.
        overlay = str(Path(work) / "test.qcow2")
        port.execute("blockdev-snapshot-sync", **{"device": "d", "snapshot-file": overlay,
                     "snapshot-node-name": "switch", "format": "qcow2"})
        node, = [n for n in port.execute("query-named-block-nodes")
                 if n["drv"] == "file" and n["file"] == overlay]
        port.execute("blockdev-add", **{"node-name": "other", "driver": "raw", "read-only": True,
                     "file": {"driver": "file", "filename": str(path)}})
        port.execute("blockdev-reopen", options=[{"node-name": "switch", "driver": "qcow2",
                     "file": node["node-name"], "backing": "other"}])
        before = statistics(port)
        result = port.line(b"READ 2048")
        # QEMU can announce this host-side format on stdio. Only allow
        # the notice naming this specific overlay, before the guest reply.
        if result.startswith(f"Formatting '{overlay}', fmt=qcow2 ".encode()):
            result = result.partition(b"\n")[2]
        require(result == b"READ refused Boot identity mismatch\r\n*", f"Wrong disk: {result[:80]!r}")
        require(statistics(port) > before and path.read_bytes() == other, "Backing disk changed")
        check_driver_dma(port)
        print("READ   replaced GPT disk refused, no writes or discards")
