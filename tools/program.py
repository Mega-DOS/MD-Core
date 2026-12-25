"""tools/program.py | Produce examples in the Stage 0 static PE32+ subset.

The examples are small machine-code payloads inside one .text-only PE image.
They are for monitor image validation and operator experiments, not production.
Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from pathlib import Path
import argparse
import struct

SPIN = bytes.fromhex("48ffc0ebfb")  # inc rax; loop, leaving RSP untouched
EXIT = bytes.fromhex("b82a000000cd80")  # exit status 42 through the Stage 0 trap


# Read the first grant's handle from MDLP+48+4. For each byte, load
# EAX=1 (write), EDX=byte and call INT 81h. A nonzero status branches
# straight to INT 80h so the program reports the failure to the Monitor.
def hello():
    message = b"Hello, Mega-DOS!"
    code = bytearray.fromhex("8b4934")
    for i, byte in enumerate(message):
        code.extend(bytes.fromhex("b801000000 ba") + struct.pack("<I", byte))
        code.extend(bytes.fromhex("cd81 85c0 0f85") + struct.pack("<i", 20 * (len(message)-1-i)))
    return bytes(code) + bytes.fromhex("cd80")


def mix():
    """Interleave binary output and a short diagnostic in a two-grant launch."""
    # This example expects the Stage 0 output, diagnostics pair. Start
    # with EAX=1 and exit before reading either handle if RDX is short.
    # CMP EDX,80 / JAE past INT 80h. Preserve each handle in its own
    # register (ESI and EDI) before the first write reuses RCX and RDX.
    code = bytearray.fromhex("b801000000 83fa50 7302 cd80 8b7134 8b7944 31db")
    output = bytes.fromhex("8bce")       # MOV ECX,ESI
    diagnostics = bytes.fromhex("8bcf")  # MOV ECX,EDI
    for handle, byte in ((output, 0), (diagnostics, ord("R")),
                         (output, 0x80), (diagnostics, ord("u")),
                         (output, 0xff), (diagnostics, ord("n")),
                         (diagnostics, 13), (diagnostics, 10)):
        # Select the handle, MOV EAX,1 (write), MOV EDX,byte, INT 81h.
        # OR EBX,EAX remembers any failure while the other stream can
        # still make progress. Return the combined status via INT 80h.
        code.extend(handle + bytes.fromhex("b801000000 ba") + struct.pack("<I", byte))
        code.extend(bytes.fromhex("cd81 09c3"))
    return bytes(code) + bytes.fromhex("89d8 cd80")


def executable(code):
    """Wrap x86-64 code bytes in the exact one-section monitor PE subset."""
    if not code or len(code) > 4096:
        raise ValueError("code must contain 1..4096 bytes")
    pe = bytearray(512)
    pe[:2] = b"MZ"
    struct.pack_into("<I", pe, 0x3c, 0x80)
    pe[0x80:0x84] = b"PE\0\0"
    struct.pack_into("<HHIIIHH", pe, 0x84, 0x8664, 1, 0, 0, 0, 240, 0x22)
    opt = 0x98
    struct.pack_into("<H", pe, opt, 0x20b)
    raw = (len(code) + 511) & ~511
    struct.pack_into("<I", pe, opt + 4, raw)
    struct.pack_into("<II", pe, opt + 16, 0x1000, 0x1000)
    struct.pack_into("<H", pe, opt + 68, 1)  # Native subsystem, no OS imports.
    struct.pack_into("<Q", pe, opt + 24, 0x40000000)
    struct.pack_into("<II", pe, opt + 32, 4096, 512)
    struct.pack_into("<II", pe, opt + 56, 8192, 512)
    struct.pack_into("<QQ", pe, opt + 72, 4096, 4096)
    struct.pack_into("<I", pe, opt + 108, 0)
    section = opt + 240
    pe[section:section + 8] = b".text\0\0\0"
    struct.pack_into("<IIII", pe, section + 8, len(code), 4096, raw, 512)
    struct.pack_into("<I", pe, section + 36, 0x60000020)
    # The raw section is a whole file-alignment unit; zero padding must not
    # be considered executable or used to validate the entry point.
    return bytes(pe) + code + bytes(raw - len(code))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", nargs="?", type=Path, default=Path("."))
    args = parser.parse_args()
    args.directory.mkdir(parents=True, exist_ok=True)
    for name, payload in (("SPIN.EXE", SPIN), ("EXIT.EXE", EXIT), ("HELLO.EXE", hello()),
                          ("MIX.EXE", mix())):
        path = args.directory / name
        path.write_bytes(executable(payload))
        print(f"Wrote {path} ({len(payload)} code bytes, 1024 image bytes)")


if __name__ == "__main__":
    main()
