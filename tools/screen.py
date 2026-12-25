"""tools/screen.py  |  Read the guest's visible pixels through QEMU.

Keep the emulator headless. Use its raw P6 screen dump even on builds
without libpng. See docs/README.md for the guest checks.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from pathlib import Path
from struct import pack
from tempfile import TemporaryDirectory
import zlib


def capture(port):
    # QEMU writes to its own working directory unless given an absolute path.
    with TemporaryDirectory() as directory:
        path = Path(directory).resolve() / "screen.ppm"
        port.execute("screendump", filename=str(path))
        magic, dimensions, depth, pixels = path.read_bytes().split(b"\n", 3)
    width, height = map(int, dimensions.split())
    if magic != b"P6" or depth != b"255" or len(pixels) != width * height * 3:
        raise ValueError("Unexpected QEMU screen format")
    return width, height, pixels


def save_screen(path, width, height, pixels):
    # PNG stores each chunk's length and checksum in big-endian order.
    # A zero filter byte before each RGB scan line preserves the raw bytes.
    def chunk(tag, data):
        return pack(">I", len(data)) + tag + data + pack(">I", zlib.crc32(tag + data))

    row = width * 3
    raw = b"".join(b"\0" + pixels[i:i+row] for i in range(0, len(pixels), row))
    header = pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
                     + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))
