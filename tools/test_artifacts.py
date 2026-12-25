"""tools/test_artifacts.py  |  Check host packet boundaries without QEMU.

The reference wire trace is in ../monitor/serial-protocol.md. For the
live round trip see check_artifacts.py and docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from io import BytesIO
from pathlib import Path
import re
import threading
import unittest

from artifacts import ACK, BadWire, CHUNK, LIMIT, Refused, packets, read_frames, upload


class Link:
    """A captured download. Only the receiver's ACKs travel the other way."""

    def __init__(self, data):
        self.data = BytesIO(data)
        self.sent = bytearray()
        self.cancel = threading.Event()

    def take(self, count):
        return self.data.read(count)

    def write(self, data):
        self.sent.extend(data)


class Files(unittest.TestCase):
    def test_trace(self):
        doc = Path(__file__).resolve().parents[1] / "monitor/serial-protocol.md"
        example = re.findall(r"^\| `([0-9A-F ]+)` \| `06` \|$", doc.read_text(), re.M)
        raw = bytes.fromhex("00 01 02 03 04 1C 1D 1E 1F FF")
        self.assertEqual(list(packets(raw)), list(map(bytes.fromhex, example)))

    def test_boundary_lengths(self):
        for n in (0, 1, CHUNK-1, CHUNK, CHUNK+1, CHUNK*2):
            payload = (bytes(range(256)) * 32)[:n]
            parts = list(packets(payload))
            self.assertEqual(len(parts), 2 + (n + CHUNK - 1)//CHUNK)
            port = Link(b"".join(parts))
            self.assertEqual(read_frames(port), payload)
            self.assertEqual(port.data.read(), b"")
            # The caller owes the final ACK only after writing the file.
            self.assertEqual(port.sent, ACK * (len(parts)-1))

    def test_damage_and_truncation(self):
        wire = b"".join(packets(b"\x1c\x1d\x1e\x1f*DROP X\r\n"))
        for i in range(len(wire)):
            with self.assertRaises(BadWire):
                read_frames(Link(wire[:i]))
            for bit in range(8):
                changed = bytearray(wire)
                changed[i] ^= 1 << bit
                with self.assertRaises(BadWire):
                    read_frames(Link(changed))

    def test_reject_before_use(self):
        for invalid in (b"", b"-1", b"2097153", b"9"*40):
            port = Link(b"\x1c" + invalid + b"\x1d")
            with self.assertRaises(BadWire):
                read_frames(port)
            self.assertFalse(port.sent)
        port = Link(b"")
        with self.assertRaises(Refused):
            upload(port, "A", bytes(LIMIT+1))
        with self.assertRaises(Refused):
            upload(port, "A\rDROP B", b"")
        self.assertFalse(port.sent)


if __name__ == "__main__":
    unittest.main()
