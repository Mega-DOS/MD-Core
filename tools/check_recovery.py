"""tools/check_recovery.py  |  Break a real COM1 upload on a running Q35.

Use the private QMP channel to check memory and interrupt the UART.
All commands and frames travel over COM1. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

import re
import select
import time
import zlib

from check_buffers import inventory, ram
from check_guest import banner, physical, require
from check_screen import compare
from keyboard import type_keys


def frame(payload):
    # Independent of the guest's bit-by-bit implementation.
    covered = str(len(payload)).encode() + b"\x02" + payload
    return b"\x01" + covered + b"\x03%08X\x04" % zlib.crc32(covered)


def check_recovery(port, directory):
    transcript = banner(port)

    def command(line, expected=b"OK\r\n*"):
        nonlocal transcript
        reply = port.line(line.encode())
        require(expected is None or reply == expected, f"{line!r} returned {reply!r}")
        transcript += line.upper() + "\r\n" + reply.decode()
        return reply.decode()

    status = command("status", None)
    scratch = int(re.search(r"Physical scratch ([0-9A-F]+)-", status)[1], 16)
    base = int(re.search(r"image ([0-9A-F]+)  map entries", status)[1], 16)
    pages = int(re.search(r"image (\d+)  retained", status)[1])
    poke = f"POKE {scratch:X} A5"
    tail = b"\x05\x06*\r\nGO 0\r\nDROP CUT\r\n" + poke.encode() + b"\r\n"

    def quiet():
        # Silence is a test observation only. Recovery always replaces
        # the whole connection, regardless of how long it has been idle.
        require(not port.buffer and not select.select([port.reader], [], [], 0.08)[0],
                "Unexpected output while command mode should be closed")
        require(physical(port, scratch, "b") == [0], "Stale POKE reached scratch")

    def begin(name, ending=b"\r\n"):
        nonlocal transcript
        port.write(b"LOAD " + name.encode() + ending)
        port.expect(b"READY LOAD\r\n")
        transcript += f"LOAD {name}\r\n"

    def interrupted(reason, bad_sync=False):
        nonlocal transcript
        port.expect(b"\x15")
        # Replay a delayed conversation, including a plausible ENQ and
        # a valid scratch write. Neither an idle gap nor a second BREAK
        # on this connection can turn those bytes into commands.
        quiet()
        port.write(tail)
        quiet()
        port.execute("chardev-send-break", id="com1")
        port.write(tail)
        quiet()
        if bad_sync:
            # A local command typed while the receiver owns COM1 must
            # also be gone by the time command mode returns.
            type_keys(port, poke.lower() + "\r")
            quiet()
            port.reset_link()
            quiet()
            port.write(b"\x06" + tail)  # wrong first byte on a new link
            port.expect(b"\x15")
            quiet()
        # Leave another burst in flight as the adapter detaches COM1.
        port.write(tail * 64)
        port.recover()
        require(physical(port, scratch, "b") == [0], "Old bytes survived reconnection")
        transcript += "INCOMPLETE\r\n*"
        print(f"{reason:16} NAK, stale DROP and {poke} ignored, fresh ENQ -> ACK *")

    command("create cut 10")
    type_keys(port, "load cut\r")
    reply = port.until(b"*")
    require(reply == b"LOAD requires binary COM1\r\n*", "Keyboard entered binary mode")
    transcript += "LOAD CUT\r\n" + reply.decode()
    type_keys(port, "po")  # never join this draft to post-recovery input
    begin("CUT")
    port.write(frame(b"BILLY12345")[:9])
    # BREAK can overtake data. Confirm that the prefix reached
    # a page in the image before interrupting this ten-byte frame.
    deadline = time.monotonic() + 3
    while True:
        image = ram(port, base, pages * 4096)
        if any(image.startswith(b"BILLY", i) for i in range(0, len(image), 4096)):
            break
        require(time.monotonic() < deadline, "Missing partial upload in guest RAM")
    quiet()
    port.execute("chardev-send-break", id="com1")
    interrupted("BREAK at 5/10", bad_sync=True)
    type_keys(port, f"ke {scratch:x} a5\r")
    reply = port.until(b"*")
    require(reply == b"Unknown command or arguments. Try HELP\r\n*", "Old keyboard draft survived")
    transcript += f"KE {scratch:X} A5\r\n" + reply.decode()
    command("peek cut 4", b"CUT +4  59\r\n*")
    command("peek cut 5", b"Outside buffer length\r\n*")
    command("load cut", b"Buffer is not empty\r\n*")

    command("create framing 10")
    begin("FRAMING", b"\r")
    # Corrupt ETX while a frame is in progress. Even commands sent in
    # the very same host write must stay inside quarantine.
    port.write(frame(b"BAD")[:-10] + b"!" + tail)
    interrupted("Wrong ETX")
    compare(port, directory / "interrupted.png", transcript)

    ten = bytes.fromhex("00 01 02 03 04 1C 1D 1E 1F FF")
    command("create checksum 10")
    begin("CHECKSUM", b"\n")
    packet = frame(ten)
    require(packet.endswith(b"977A2CF0\x04"), "Published example changed")
    port.write(packet[:-2] + b"1\x04")
    interrupted("Bad CRC")
    command("create limit 9")
    begin("LIMIT")
    port.write(packet)
    interrupted("10 into 9")

    # A fresh transaction can succeed. The complete payload includes
    # every possible data byte, a prompt and the very same stale commands.
    payload = bytes(range(256)) + tail
    for name, data in (("RETRY", ten), ("ALL", payload), ("ZERO", b"")):
        command(f"create {name} {max(1, len(data))}")
        begin(name)
        port.write(frame(data))
        port.expect(b"\x06*")
        transcript += "COMPLETE\r\n*"
    image = ram(port, base, pages * 4096)
    require(any(image.startswith(payload, i) for i in range(0, len(image), 4096)),
            "Binary payload differs in guest memory")
    command("load all", b"Buffer is not empty\r\n*")
    command("peek all ff", b"ALL +FF  FF\r\n*")
    command("peek all 0", b"ALL +0  00\r\n*")
    rows = [("CUT", 5, 10, "INCOMPLETE"), ("FRAMING", 3, 10, "INCOMPLETE"),
            ("CHECKSUM", 10, 10, "INCOMPLETE"), ("LIMIT", 0, 9, "INCOMPLETE"),
            ("RETRY", 10, 10, "COMPLETE"), ("ALL", len(payload), len(payload), "COMPLETE"),
            ("ZERO", 0, 1, "COMPLETE")]
    print(command("buffers", inventory(2097152 - 4096*len(rows), *rows).encode())[:-1], end="")
    command(f"peek {scratch:X}", f"Physical {scratch:X}  00\r\n*".encode())
    changed = f"Physical {scratch:X}  A5\r\n*".encode()
    command(poke, changed)
    command(f"peek {scratch:X}", changed)
    require(physical(port, scratch, "b") == [0xa5], "Fresh POKE failed")
    print(f"Fresh {poke} changed scratch from 00 to A5, verified through QMP")
    compare(port, directory / "recovery.png", transcript)
    require(port.send_break() == b"BREAK\r\n*", "Ordinary prompt BREAK failed after recovery")
