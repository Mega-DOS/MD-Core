"""test/q35/execution/object_output.py | Independent post-link byte checks.

These fixtures never supply objects to the guest. See monitor/docs/operator.md.
Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from struct import pack, unpack_from

from test.q35.startup.check_guest import require
from tools.build.program import _image

ABI = pack("<8sHHHHBBBBIII", b"Mega-DOS", 1, 32, 0, 0x8664, 1, 1, 1, 0, 0, 0, 0)
CALL = bytes.fromhex("55 4889e5 e8 00000000 c9 c3")
MOVE = bytes.fromhex("48c7c0 2a000000 c3")
MAIN = pack("<IIIhHBB", 0, 4, 0, 1, 0, 2, 0)
NAME = pack("<I", 17) + b"program_main\0"


def section(name, flags, size, raw, fixup=0):
    return pack("<8s8xIII4xH2xI", name, size, raw, fixup, bool(fixup), flags)


def object_bytes(name):
    """Compute whole objects from the hand-written fixture encodings."""
    if name == "A":
        # Both sites name symbol 1, the external helper. REL32 and ADDR64
        # retain their respective in-place addends until the native link.
        return (pack("<HHIIIHH", 0x8664, 3, 0, 211, 2, 0, 0)
                + section(b".text", 0x60300020, 11, 140, 191)
                + section(b".rdata", 0x40400040, 8, 151, 201)
                + section(b".mdabi", 0x100800, 32, 159)
                + CALL + pack("<Q", 8) + ABI
                + pack("<IIHIIH", 5, 1, 4, 0, 1, 1) + MAIN
                + pack("<8sIhHBB", b"helper", 0, 0, 0, 2, 0) + NAME)
    code, abi, symbol, strings = MOVE, ABI, b"", pack("<I", 4)
    if name == "C":
        code = b"\xc3"
    elif name == "S":
        abi, symbol, strings = b"MD0-SYSV-LP64-NR", MAIN, NAME
    else:
        require(name in ("B", "D"), "Unknown helper")
        symbol = pack("<8sIhHBB", b"helper", 0, 1, 0, 2, 0)
        if name == "D":
            code = bytes.fromhex("48c7c0 2b000000 c3")
    return (pack("<HHIIIHH", 0x8664, 2, 0, 100+len(code)+len(abi), bool(symbol), 0, 0)
            + section(b".text", 0x60300020, len(code), 100)
            + section(b".mdabi", 0x100800, len(abi), 100+len(code))
            + code + abi + symbol + strings)


def check_collection(data, members, limit=128*1024):
    require(len(members) in (2, 3, 4) and 8 <= len(data) <= limit and
            unpack_from("<4sI", data) == (b"MDL0", len(members)), "Bad collection header")
    cursor = 8
    for i, obj in enumerate(members, 1):
        require(cursor+4 <= len(data) and obj and unpack_from("<I", data, cursor)[0] == len(obj),
                f"Wrong input {i} length")
        cursor += 4
        require(data[cursor:cursor+len(obj)] == obj, f"Wrong input {i} bytes")
        cursor += len(obj)
    require(cursor == len(data), "Trailing collection bytes")


def image_bytes(order):
    """The shortest object comes first. The helper precedes the caller."""
    prefix = bytes.fromhex("cd80 0f0b cccccc")
    if order == "S":
        code = bytes.fromhex("e8 07000000") + prefix + MOVE
        sections = []
    else:
        # With C, one RET and three padding bytes precede the helper.
        pad = bytes.fromhex("c3 000000") if "C" in order else b""
        stub = b"\xe8" + pack("<i", 15+len(pad)) + prefix
        helper = bytes.fromhex("48c7c0") + pack("<i", 43 if "D" in order else 42) + b"\xc3"
        code = stub + pad + helper + CALL[:5] + pack("<i", -17) + CALL[9:]
        pointer = 0x40001000 + 12 + len(pad) + 8
        sections = [(b".rdata", pack("<Q", pointer), 8, 0x40000040)]
    return _image([(b".text", code, len(code), 0x60000020), *sections], 4096, 16384)
