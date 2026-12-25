"""monitor/tests/test_serial_protocol.py  |  Verify the proposed binary frames.

These tests run entirely on the host. They do not advertise transfer
commands in the guest. See ../docs/README.md for the working text path.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from pathlib import Path
import re
import unittest
import zlib


def frame(payload):
    # CRC coverage starts at the first decimal digit and includes STX.
    # The framing bytes before and after this slice are checked separately.
    covered = str(len(payload)).encode("ascii") + b"\x02" + payload
    return b"\x01" + covered + b"\x03%08X\x04" % zlib.crc32(covered)


def decode(packet, capacity):
    """Check a single captured frame independently of the host's CRC library."""
    if not packet.startswith(b"\x01"):
        raise ValueError("SOH")
    start = packet.index(b"\x02", 1)
    if start == 1:
        raise ValueError("missing length")
    size = 0
    for byte in packet[1:start]:
        digit = byte - 48
        # Check before multiplying. Python integers can grow, but the guest
        # must be able to reject each digit using fixed-width arithmetic.
        if not 0 <= digit <= 9 or digit > capacity or size > (capacity - digit) // 10:
            raise ValueError("length")
        size = 10 * size + digit
    end = start + 1 + size
    if len(packet) != end + 10 or packet[end] != 3 or packet[-1] != 4:
        raise ValueError("boundary")
    crc = 0xFFFFFFFF
    for byte in packet[1:end]:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ (0xEDB88320 if crc & 1 else 0)
    if packet[end + 1:-1] != b"%08X" % (crc ^ 0xFFFFFFFF):
        raise ValueError("CRC")
    return packet[start + 1:end]


class FrameExamples(unittest.TestCase):
    def test_published_examples(self):
        doc = (Path(__file__).resolve().parents[1] / "serial-protocol.md").read_text()
        examples = re.findall(r"^```text\n([0-9A-F ]+)\n```$", doc, re.MULTILINE)
        self.assertEqual(len(examples), 2)
        for line, payload in zip(examples, (bytes.fromhex("00 01 02 03 04 1C 1D 1E 1F FF"), b"")):
            raw = bytes.fromhex(line)
            self.assertEqual(raw, frame(payload))
            self.assertEqual(decode(raw, len(payload)), payload)
            # Damage each bit of the published frame in isolation, including
            # delimiters and length. Every mutation must fail verification.
            for bit in range(8 * len(raw)):
                changed = bytearray(raw)
                changed[bit // 8] ^= 1 << (bit % 8)
                with self.assertRaises(ValueError):
                    decode(changed, len(payload))

    def test_counted_data_and_capacity(self):
        payload = bytes(range(256)) + b"\r\n* GO FFFF\r\n"
        raw = frame(payload)
        self.assertEqual(decode(raw, len(payload)), payload)
        with self.assertRaises(ValueError):
            decode(raw, len(payload) - 1)
        for cut in range(len(raw)):
            with self.assertRaises(ValueError):
                decode(raw[:cut], len(payload))

    def test_bad_sizes_and_framing(self):
        for size in (b"", b"+1", b"-1", b" 1", b"1K", b"9" * 100):
            with self.assertRaisesRegex(ValueError, "length"):
                decode(b"\x01" + size + b"\x02", 65536)
        for raw in (frame(b"ABC").lower(), frame(b"") + b"\r\n", b"\x05" + frame(b"")):
            with self.assertRaises(ValueError):
                decode(raw, 65536)


if __name__ == "__main__":
    unittest.main()
