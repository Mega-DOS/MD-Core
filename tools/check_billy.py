"""tools/check_billy.py  |  Check hand-entered bytes on disposable Q35.

Use the live STATUS address. COM1 carries commands, while QMP independently
observes physical memory and mappings. See ../monitor/docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from artifacts import upload
from check_buffers import examination, ram
from check_guest import banner, check_status, require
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


def check_billy(base, vga, guest, directory):
    with guest(*base, extra=vga) as port:
        check_placement(port)
