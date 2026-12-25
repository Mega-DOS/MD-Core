"""tools/check_storage.py  |  Exercise the ring 3 NVMe driver over COM1.

Use only the disposable Q35 disk. See ../driver/docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from check_guest import require
from check_driver_dma import check_driver_dma


def check_driver(port):
    identity = b"NVMe MD0001 NS 1 blocks 135168 bytes 512"
    for command, expected in ((b"TEST NVME", identity),
                              (b"TEST DRIVERFAULT", b"Driver fault 40208000"),
                              (b"TEST NVME", identity)):
        reply = port.line(command)
        require(reply.startswith(expected) and b"  CS 33" in reply, f"Driver: {reply!r}")
        check_driver_dma(port)
        print(reply.decode().strip())
