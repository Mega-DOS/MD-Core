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
        transcript += line.upper() + "\r\n" + reply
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
    command("put source 42494c4c59", keyboard=True)
    command("peek source 4", "SOURCE +4  59")
    command("peek source 5", "Outside buffer length", keyboard=True)
    both = inventory(983040, ("SOURCE", 5, 65536, "COMPLETE"), obj)
    listing(both)
    compare(port, directory / "buffers.png", transcript)

    # Locate the five real bytes, independent of layout and linker changes.
    # The displayed ASCII hex string in the terminal is a different sequence.
    image = ram(port, base, pages * 4096)
    matches = [i for i in range(0, len(image), 4096) if image.startswith(b"BILLY", i)]
    require(len(matches) == 1, "Missing or ambiguous aligned buffer data")
    address = base + matches[0]
    command(f"poke {address:X} ff", "Outside physical scratch. See STATUS")
    command(f"peek {address:X}", "Outside physical scratch. See STATUS")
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
    # Leave live data at shutdown. The next boot must start empty.
    command("create left 4K")
    command("put left 01")
