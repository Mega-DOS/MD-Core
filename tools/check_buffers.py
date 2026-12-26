"""tools/check_buffers.py  |  Exercise monitor RAM on a booted Q35.

Use both keyboard and serial commands. QEMU can inspect the disposable
guest's backing pages independently. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from pathlib import Path
import re
from tempfile import TemporaryDirectory

from check_guest import banner, require
from check_screen import compare
from keyboard import type_keys


def ram(port, base, length):
    # Only the host test gets a physical view of this private storage.
    # Keep the snapshot inside a temporary directory for this one check.
    with TemporaryDirectory() as directory:
        path = Path(directory).resolve() / "pages.bin"
        port.execute("pmemsave", val=base, size=length, filename=str(path))
        return path.read_bytes()


def inventory(free, *rows):
    result = "NAME                LENGTH  CAPACITY  STATE\r\n"
    for name, length, capacity, state in rows:
        result += f"{name:16}{length:10}{capacity:10}  {state}\r\n"
    return result + f"Buffer RAM {free} / 2097152 bytes free in image (4 KiB pages)\r\n*"


def examination(start, data):
    # Compute the expected text from known bytes independently of the
    # guest's formatter. A missing byte gets a space, a real NUL a dot.
    rows = []
    for offset in range(0, min(len(data), 64), 16):
        row = data[offset:offset+16]
        first = row[:8].hex(" ").upper()
        second = row[8:].hex(" ").upper()
        chars = "".join(chr(c) if 32 <= c <= 126 else "." for c in row)
        rows.append(f"{start+offset:08X}  {first:23}  {second:23}  |{chars:16}|")
    return "\r\n".join(rows)


def check_buffers(port, directory):
    transcript = banner(port)

    def command(line, expected="OK", keyboard=False):
        nonlocal transcript
        if keyboard:
            type_keys(port, line + "\r")
            reply = port.until(b"*").decode()
        else:
            reply = port.line(line.encode()).decode()
        if expected is not None:
            require(reply == expected + "\r\n*", f"{line!r} returned {reply!r}")
        transcript += (line.upper() + "\r\n" if len(line) <= 79 else "") + reply
        return reply

    def listing(expected):
        actual = command("buffers", None)
        require(actual == expected, f"Unexpected inventory {actual!r}")

    status = command("status", None)
    base = int(re.search(r"image ([0-9A-F]+)  map entries", status)[1], 16)
    pages = int(re.search(r"image (\d+)  retained", status)[1])
    require(pages > 512, "Pool missing from guest accounting")
    empty = inventory(2097152)
    listing(empty)
    command("create source 64k", keyboard=True)
    command("create object 1m")
    obj = ("OBJECT", 0, 1048576, "EMPTY")
    listing(inventory(983040, ("SOURCE", 0, 65536, "EMPTY"), obj))
    command("peek source 0", "Outside buffer length")
    command("exam source 0", "Outside buffer length")
    command("put source 42494c4c59", keyboard=True)
    command("peek source 4", "SOURCE +4  59")
    command("peek source 5", "Outside buffer length", keyboard=True)
    both = inventory(983040, ("SOURCE", 5, 65536, "COMPLETE"), obj)
    listing(both)
    compare(port, directory / "buffers.png", transcript)

    command("exam sOuRcE 0", examination(0, b"BILLY"), keyboard=True)
    command("exam source 4", examination(4, b"Y"))
    command("exam source 5", "Outside buffer length")
    command("exam source 0 1", "Too many arguments")
    command("exam missing 0", "No such buffer")
    command("exam source FFFFFFFFFFFFFFFF", "Outside buffer length")
    command("exam source 10000000000000000", "Expected hexadecimal offset")
    command("exam source -1", "Expected hexadecimal offset")
    command("exam 10000000000000000", "Expected hexadecimal address")

    # The last row stops exactly at the page boundary. Include a literal
    # star (the prompt byte), a line feed and non-ASCII data. No following
    # reply may inherit even a single character from this display.
    lo, hi = (int(s, 16) for s in re.search(r"scratch ([0-9A-F]+)-([0-9A-F]+)", status).groups())
    command(f"exam {lo:X}", examination(lo, bytes(64)))
    sample = b"*a\n~\x7f\xff"
    start = hi + 1 - len(sample)
    for i, byte in enumerate(sample):
        command(f"poke {start+i:X} {byte:X}", f"Physical {start+i:X}  {byte:02X}")
    command(f"exam {start:X}", examination(start, sample))
    command(f"exam {hi:X}", examination(hi, sample[-1:]), keyboard=True)
    compare(port, directory / "exam-scratch.png", transcript)
    for outside in (lo-1, hi+1, 0, 0xffffffffffffffff):
        command(f"exam {outside:X}", "Outside physical scratch. See STATUS")
    require(ram(port, start, len(sample)) == sample, "EXAM changed scratch")
    require(port.line(b"") == b"*", "Empty command lost its bare prompt")
    print("EXAM   named length, partial rows, scratch limits and literal star passed")

    # Locate the five real bytes, independent of layout and linker changes.
    # The displayed ASCII hex string in the terminal is a different sequence.
    image = ram(port, base, pages * 4096)
    matches = [i for i in range(0, len(image), 4096) if image.startswith(b"BILLY", i)]
    require(len(matches) == 1, "Missing or ambiguous aligned buffer data")
    address = base + matches[0]
    command(f"poke {address:X} ff", "Outside physical scratch. See STATUS")
    command(f"peek {address:X}", "Outside physical scratch. See STATUS")
    command(f"exam {address:X}", "Outside physical scratch. See STATUS")
    for line, error in (
        ("create SoUrCe 1", "Buffer already exists"),
        ("create .. 1", "Invalid buffer name"),
        ("create a/b 1", "Invalid buffer name"),
        ("create bad 18446744073709551617", "Invalid buffer capacity"),
        ("create bad 17592186044417M", "Invalid buffer capacity"),
        ("create too_big 983041", "Not enough buffer RAM"),
        ("put source 00", "Buffer is not empty"),
        ("peek source FFFFFFFFFFFFFFFF", "Outside buffer length"),
        ("peek source 10000000000000000", "Expected hexadecimal offset"),
        ("drop source extra", "Unknown command or arguments. Try HELP"),
    ):
        command(line, error)
        listing(both)
    command("peek source 0", "SOURCE +0  42")
    require(ram(port, address, 5) == b"BILLY", "A rejected command changed the bytes")
    command("drop source")
    require(ram(port, address, 65536) == bytes(65536), "Dropped pages were not cleared")
    listing(inventory(1048576, obj))
    command("create source 1")
    command("peek source 0", "Outside buffer length")
    command("put source B", "Expected hex byte pairs")
    command("put source 4Z", "Expected hex byte pairs")
    command("put source 0102", "Exceeds buffer capacity")
    listing(inventory(1044480, ("SOURCE", 0, 1, "EMPTY"), obj))
    command("put source -")
    command("exam source 0", "Outside buffer length")
    listing(inventory(1044480, ("SOURCE", 0, 1, "COMPLETE"), obj))
    command("drop source")
    command("drop object")
    listing(empty)
    command("create all 2M")
    command("create extra 1", "Not enough buffer RAM")
    listing(inventory(0, ("ALL", 0, 2097152, "EMPTY")))
    command("drop all")
    listing(empty)
    print("RAM    two inputs, inventory, limits, physical refusal, wipe and full reuse passed")
    # Hold an unfinished keyboard command through a serial submission.
    # Both forms exactly fill the reservation. Mixed digit case, leading
    # zero and high bytes must survive both editors and binary SAVE.
    from artifacts import export
    data = bytes.fromhex("00 48 31 c0 ff")
    command("create test 5")
    command("create packed 5")
    before = command("buffers", None)
    for value, reason in (
        ("", "Unknown command or arguments. Try HELP"),
        ("4 8", "Expected hex byte pairs"), ("00 48 31 c", "Expected hex byte pairs"),
        ("00 48 31 Cg", "Expected hex byte pairs"), ("- ff", "Expected hex byte pairs"),
        ("00 -", "Expected hex byte pairs"), ("00 48 31 c0 ff 00", "Exceeds buffer capacity"),
        ("00".ljust(71), "Invalid command line"),
    ):
        command("put test " + value, reason)
        listing(before)
        command("exam test 0", "Outside buffer length")
    command("create extra 1 junk", "Too many arguments")
    command("run test - - - extra", "Too many arguments")
    listing(before)
    type_keys(port, "put test 00 48 ")
    compare(port, directory / "put-draft.png", transcript, "PUT TEST 00 48 ")
    command("put packed 004831C0ff")
    compare(port, directory / "put-shared.png", transcript, "PUT TEST 00 48 ")
    type_keys(port, "31 c0 fF\r")
    reply = port.until(b"*").decode()
    require(reply == "OK\r\n*", f"Lost spaced keyboard input: {reply!r}")
    transcript += "PUT TEST 00 48 31 C0 FF\r\n" + reply
    for name in ("test", "packed"):
        command("put " + name + " aa bb", "Buffer is not empty")
        command("exam " + name + " 0", examination(0, data))
    compare(port, directory / "put.png", transcript)
    with TemporaryDirectory() as temp:
        for name in ("test", "packed"):
            path, size = export(port, name, Path(temp) / name)
            require(size == 5 and path.read_bytes() == data, "Wrong PUT export")
            command("drop " + name)
        command("create mixed 5")
        command("put mixed 00  4831 c0 FF".ljust(79))
        command("exam mixed 0", examination(0, data))
        command("drop mixed")
        command("create zero 1")
        command("put zero -")
        path, size = export(port, "zero", Path(temp) / "zero")
        require(not size and not path.read_bytes(), "Nonempty dash result")
        command("drop zero")
    listing(empty)
    print("PUT    keyboard and COM1 exported 00 48 31 C0 FF, malformed input left RAM unchanged")
    # Leave live data at shutdown. The next boot must start empty.
    command("create left 4K")
    command("put left 01")
