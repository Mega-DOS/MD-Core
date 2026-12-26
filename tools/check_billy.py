"""tools/check_billy.py  |  Check hand-entered bytes on disposable Q35.

Use the live STATUS address. COM1 carries commands, while QMP independently
observes physical memory and mappings. See ../monitor/docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

import re

from artifacts import upload
from check_buffers import examination, ram
from check_guest import banner, check_status, require
from check_screen import compare
from keyboard import type_keys
from check_streams import check_bytes, command


def placed(start, size):
    return f"Placed {start:X}-{start+size-1:X}  {size} bytes"


def check_placement(port):
    from program import SPIN, executable
    ready = banner(port)
    status = port.line(b"status").decode()
    lo, hi = check_status(port, ready, status, 1280 * 800 * 4)
    page = bytes(range(256))*16
    command(port, "create full 8K")
    upload(port, "full", page)
    command(port, "place full", placed(lo, len(page)))
    require(ram(port, lo, 4096) == page, "Full-page placement changed bytes")
    command(port, "exam full 0", examination(0, page))
    command(port, f"exam {lo:x}", examination(lo, page))
    command(port, "drop full")

    short = b"\x48\x31\xc0"
    command(port, "create test 64")
    command(port, "put test 4831c0")
    command(port, "exam test 0", examination(0, short))
    expected = bytearray(page)
    for offset in (0x2b, 4093):
        start = lo + offset
        command(port, f"place test {start:x}", placed(start, 3))
        expected[offset:offset+3] = short
        command(port, f"exam {start:x}", examination(start, expected[offset:]))
        require(ram(port, lo, 4096) == expected, "Placement changed neighboring bytes")
        check_bytes(port, "test", short)

    command(port, "create zero 1")
    command(port, "put zero -")
    command(port, "create big 8K")
    upload(port, "big", page + b"!")
    command(port, "create idle 4")
    command(port, "create loop 4K")
    upload(port, "loop", executable(SPIN))
    command(port, "create cut 4")
    port.write(b"run loop - cut\r\n")
    port.expect(b"Running\r\n")
    require(port.send_break() == b"BREAK  suspended\r\n*", "Failed to park guest")
    for name in ("loop", "cut"):
        command(port, f"place {name}", "PLACE refused Buffer in use")
    command(port, "abort", "Output incomplete\r\nAborted")
    inventory = port.line(b"buffers")
    outside = "Outside physical scratch. See STATUS"
    for args, reason in (
        ("missing", "No such buffer"), ("idle", "Buffer is empty"),
        ("zero", "No bytes to place"), ("cut", "Incomplete output. Use DUMP"),
        ("big", outside), (f"test {lo-1:x}", outside), (f"test {hi+1:x}", outside),
        (f"test {hi-1:x}", outside), ("test ffffffffffffffff", outside),
        ("test 10000000000000000", "Expected hexadecimal address"),
        ("test -1", "Expected hexadecimal address"),
    ):
        command(port, "place " + args, "PLACE refused " + reason)
        require(port.line(b"buffers") == inventory, f"Changed inventory for {args}")
        require(ram(port, lo, 4096) == expected, f"Damaged scratch for {args}")
    check_bytes(port, "test", short)
    command(port, "drop test")
    require(ram(port, lo, 4096) == expected, "Scratch depended on source lifetime")
    check_status(port, ready, port.line(b"status").decode(), 1280 * 800 * 4)
    print(f"PLACE  {lo:X}-{hi:X} exact fit, {lo+0x2b:X} and {hi-2:X}, refusals preserved page")


def check_patch(port, directory):
    ready = banner(port)
    status = port.line(b"status").decode()
    lo, hi = check_status(port, ready, status, 1280 * 800 * 4)
    transcript = ready + "STATUS\r\n" + status
    start = lo + 0x20
    target = start + 1
    original = b"\xb0\x41\xf4"
    patched = b"\xb0\xc1\xf4"
    expected = bytearray(4096)

    def submit(line, response="OK"):
        nonlocal transcript
        transcript += line.upper() + "\r\n" + command(port, line, response)

    submit("create test 16")
    submit("put test b0 41 f4")
    submit(f"place test {start:x}", placed(start, 3))
    submit("exam test 0", examination(0, original))
    submit(f"exam {start:x}", examination(start, original.ljust(64, b"\0")))
    submit(f"peek {target:x}", f"Physical {target:X}  41")

    # The serial half-command must stay private while the keyboard
    # changes one byte. Both consoles see the result before EXAM runs.
    port.write(b"ex")
    edit = f"poke {target:x} c1"
    type_keys(port, edit + "\r")
    reply = port.until(b"*").decode()
    require(reply == f"Physical {target:X}  C1\r\n*", f"Keyboard patch failed: {reply!r}")
    transcript += edit.upper() + "\r\n" + reply
    compare(port, directory / "patch-keyboard.png", transcript)
    reply = port.line(f"am {start:x}".encode()).decode()
    require(reply == examination(start, patched.ljust(64, b"\0")) + "\r\n*", "Lost EXAM draft")
    transcript += f"EXAM {start:X}\r\n" + reply
    submit("exam test 0", examination(0, original))
    submit("peek test 1", "TEST +1  41")
    compare(port, directory / "patch-serial.png", transcript)
    expected[0x20:0x23] = patched
    require(ram(port, lo, 4096) == expected, "Patch changed more than the selected byte")
    require(f"{'TEST':16}{3:10}{16:10}  COMPLETE\r\n".encode() in port.line(b"buffers"),
            "Physical edit changed the source reservation")
    check_bytes(port, "test", original)
    check_status(port, ready, port.line(b"status").decode(), 1280 * 800 * 4)

    command(port, f"place test {start:x}", placed(start, 3))
    expected[0x20:0x23] = original
    require(ram(port, lo, 4096) == expected, "Replacement did not restore original bytes")
    command(port, "drop test")
    command(port, f"peek {target:x}", f"Physical {target:X}  41")
    for address, byte in ((target, 0x80), (lo, 0xaa), (hi, 0x55)):
        command(port, f"poke {address:x} {byte:x}", f"Physical {address:X}  {byte:02X}")
        expected[address-lo] = byte
    command(port, f"exam {lo:x}", examination(lo, expected))
    command(port, f"exam {hi:x}", examination(hi, b"\x55"))
    image = int(re.search(r"image ([0-9A-F]+)  map entries", status)[1], 16)
    for address in (lo-1, hi+1, image, 0xfee00000):
        for verb in ("peek", "exam", "poke"):
            suffix = " 00" if verb == "poke" else ""
            command(port, f"{verb} {address:x}{suffix}", "Outside physical scratch. See STATUS")
    for byte in ("1g", "100"):
        command(port, f"poke {target:x} {byte}", "Expected hexadecimal address and byte")
    require(ram(port, lo, 4096) == expected, "Invalid edit changed scratch")
    check_status(port, ready, port.line(b"status").decode(), 1280 * 800 * 4)
    print(f"PATCH  {target:X} 41 -> C1 -> 41 -> 80 after drop, both consoles and page limits")


def check_billy(base, vga, guest, directory):
    with guest(*base, extra=vga) as port:
        check_placement(port)
    with guest(*base, extra=vga) as port:
        check_patch(port, directory)
