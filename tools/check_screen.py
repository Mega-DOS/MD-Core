"""tools/check_screen.py  |  Compare actual Q35 pixels with the serial transcript.

Reconstruct both measured OVMF displays independently of the guest C
renderer. The two share only the font data. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from ast import literal_eval
from pathlib import Path
from typing import NamedTuple
import re
import time

from check_guest import (HELP, banner, boot_record, check_status, pci_function, physical,
                         region_range, require)
from screen import capture, save_screen
from engine import MACHINES


def font_rows():
    # Each named initializer starts with a printable ASCII literal. The C
    # compiler supplies zeroes for the remaining rows, as we do here.
    source = (Path(__file__).resolve().parents[1] / "display/font.h").read_text()
    font = {}
    for char, values in re.findall(r"\[('(?:\\.|.)')\] = \{([^}]+)\}", source):
        mask = bytes(int(n, 16) for n in values.split(", "))
        require(len(mask) <= 9 and max(mask) < 32, f"Bad glyph {char}")
        font[literal_eval(char)] = mask.ljust(9, b"\0")
    require(set(font) == set(map(chr, range(32, 127))) and len(set(font.values())) == 95,
            "Missing or indistinguishable printable characters")
    return font


def layout(width, height):
    # Worked layouts from display/docs. Keep these independent of the
    # guest's scaling and centering decisions.
    if (width, height) == (1280, 800):
        return 2, 24, 16
    if (width, height) == (800, 600):
        return 1, 92, 108
    raise ValueError(f"Unexpected OVMF mode {width} x {height}")


class Mode(NamedTuple):
    base: int
    width: int
    height: int
    stride: int
    visible_bytes: int


def video_mode(port):
    # The QEMU VGA register page exposes the Bochs display interface.
    # Words 1..3 describe visible pixels and depth. Word 6 counts pixels
    # per scan line. Require an enabled linear mode at origin (0, 0).
    registers, _ = region_range(port, "bochs dispi interface")
    w, h, depth, flags, _, stride, _, x, y = physical(port, registers + 2, "h", 9)
    layout(w, h)
    require(depth == 32 and flags & 0x41 == 0x41 and stride >= w and x == y == 0,
            "Unexpected VGA pixel layout")
    base, capacity = region_range(port, "vga.vram")
    pci = pci_function(port, "VGA").configuration
    # BAR0 (+0x10) must be prefetchable (bit 3). BAR2 exposes Bochs
    # registers at +0x500. Compare both decoders with the QEMU memory tree.
    bar, _, control = physical(port, pci + 0x10, "w", 3)
    size = 4 * ((h - 1) * stride + w)
    require(bar == base | 8 and control + 0x500 == registers
            and size <= capacity == 16 * 1024 * 1024, "VGA BAR or extent mismatch")
    print(f"QMP    VGA {base:X} {w}x{h} stride {stride} depth {depth}, {(size+4095)//4096} pages")
    return Mode(base, w, h, stride, size)


def video_bytes(port):
    return video_mode(port).visible_bytes


def compare(port, path, transcript, draft=""):
    width, height, actual = capture(port)
    scale, origin_x, origin_y = layout(width, height)
    expected = bytearray(width * height * 3)
    font = font_rows()
    accent, foreground = bytes.fromhex("52f7cb"), bytes.fromhex("e0efff")

    # The monitor adds the edited command after each prompt on screen.
    # Wrap entire lines, then take the last 32, independent of the guest's
    # circular buffer. Both modes have an 88 by 32 grid.
    lines = []
    for line in transcript.split("\r\n"):
        lines.extend(line[i:i+88] for i in range(0, max(1, len(line)), 88))
    visible = lines[-32:]
    require(visible[-1] == "*", "Missing final prompt")
    visible[-1] += draft
    for y, line in enumerate(visible):
        # BREAK and an invalid submission discard the draft. Only the
        # prompt is mint when a reply replaces unsubmitted input.
        discarded = line in ("*BREAK", "*Invalid command line")
        for x, char in enumerate(line):
            ink = accent if line.startswith("*") and (x == 0 or not discarded) else foreground
            for row, mask in enumerate(font[char]):
                for bit in range(5):
                    if mask & (16 >> bit):
                        left = origin_x + scale * (7*x + 1 + bit)
                        top = origin_y + scale * (12*y + 1 + row)
                        for scan in range(top, top + scale):
                            start = 3 * (width*scan + left)
                            expected[start:start+3*scale] = ink * scale
    # Underline the cell after the prompt and any pending local input.
    top = origin_y + scale * (12*(len(visible)-1) + 10)
    for scan in range(top, top + scale):
        start = 3 * (width*scan + origin_x + 7*scale*len(visible[-1]))
        expected[start:start+21*scale] = accent * (7*scale)

    # A serial prompt acknowledges the preceding paint. A keyboard edit
    # sends no bytes on COM1, so wait for the pixels themselves to agree.
    deadline = time.monotonic() + 2
    while expected != actual and draft and time.monotonic() < deadline:
        time.sleep(0.01)
        w, h, actual = capture(port)
        require((w, h) == (width, height), f"Unexpected OVMF mode {w} x {h}")
    save_screen(path, width, height, actual)
    if expected != actual:
        first = next(i for i, pair in enumerate(zip(expected, actual)) if pair[0] != pair[1])
        y, x = divmod(first // 3, width)
        raise RuntimeError(f"First different pixel at ({x}, {y}) in {path}")
    print(f"QMP    {width*height:,} pixels match COM1 and the cursor in {path.name}")
    return width, height


def check_screen(port, directory, supported):
    ready = banner(port)
    if supported:
        width, height = compare(port, directory / "first-prompt.png", ready)
        mode = video_mode(port)
        require((width, height) == (mode.width, mode.height), "Display registers disagree with QMP")
        # Check the first star in physical VRAM as well as in the dump.
        scale, x, y = layout(width, height)
        base, stride = mode.base, mode.stride
        # Three 12-pixel rows plus the border and one blank glyph row.
        offset = (y + 38*scale) * stride + x + 3*scale
        dot, = physical(port, base + 4 * offset, "w")
        require(dot == 0x0052f7cb, f"First star pixel in video RAM was {dot:08X}")
    help_text = port.line(b"helx\bp").decode()
    require(help_text == HELP, "Bad HELP with VGA present")
    status = port.line(b"STATUS").decode()
    check_status(port, ready, status, mode.visible_bytes if supported else 0)
    if supported:
        require(f"GOP {base:X}  {width}x{height}  stride {stride}  BGRx\r\n" in status,
                "GOP does not match QMP display")
    else:
        require("GOP " not in status, "Unsupported display accepted")
        print("Unrecognized VGA size, no video pages, COM1 works")
        return

    registers = port.line(b"REGS").decode()
    failure = port.line(b"TEST FAIL").decode()
    require(registers.startswith("Monitor  CS 8") and failure == "FAIL  expected test failure\r\n*",
            "Unexpected register or stream reply")
    transcript = (ready + "HELP\r\n" + help_text + "STATUS\r\n" + status
                  + "REGS\r\n" + registers + "TEST FAIL\r\n" + failure)
    compare(port, directory / "monitor.png", transcript)
    regions = port.line(b"MAP").decode()
    require(regions.count("\r\n") > 32, "MAP did not force a scroll")
    transcript += "MAP\r\n" + regions
    compare(port, directory / "scroll.png", transcript)
    require(port.line(b"HELP").decode() == HELP, "Lost serial input after scroll")
    compare(port, directory / "after-scroll.png", transcript + "HELP\r\n" + HELP)
    return dict(boot_record(port, ready, status, help_text, regions), gop=mode._asdict(),
                framebuffer=region_range(port, "vga.vram"))


def check_no_serial(port, image, screen=None):
    """A missing UART must stop this EFI image even without a screen."""
    deadline = time.monotonic() + 20
    while time.monotonic() < deadline:
        regs = port.hmp("info registers")
        if "HLT=1" in regs and not int(re.search(r"RFL=([0-9a-f]+)", regs)[1], 16) & 0x200:
            # Firmware also halts while waiting. Require the CLI, HLT pair
            # in a matching window of the image we put on this disk.
            rip = int(re.search(r"RIP=([0-9a-f]+)", regs)[1], 16)
            if 32 <= rip < MACHINES["q35"].ram_mib * 1024 * 1024:
                window = bytes(physical(port, rip - 32, "b", 32))
                if window.endswith(b"\xfa\xf4") and window in image:
                    break
        time.sleep(0.05)
    else:
        raise RuntimeError("No terminal Stage 0 halt after removing COM1")
    if screen:
        width, height, pixels = capture(port)
        save_screen(screen, width, height, pixels)
        message = "STOP  Stage 0 requires a serial console"
        font = font_rows()
        # Firmware draws a pair of pixels per dot on the two test modes.
        left, top = (width - 14 * len(message)) // 2, (height - 24) // 2
        bg, fg = bytes.fromhex("381420"), bytes.fromhex("fff1d2")
        expected = bytearray(bg * (width * height))
        for index, char in enumerate(message):
            for row, bits in enumerate(font[char]):
                for x in range(5):
                    if bits & (16 >> x):
                        for y in range(2):
                            offset = ((top + 2 + row * 2 + y) * width + left + 14 * index + 2 + 2 * x) * 3
                            expected[offset:offset + 6] = fg * 2
        require(pixels == expected, "Missing or incorrect serial failure message")
        print(f"QMP    no COM1, {width} x {height} pixels match the Stage 0 stop message")
    time.sleep(0.1)
    stopped = port.hmp("info registers")
    require("HLT=1" in stopped and int(re.search(r"RIP=([0-9a-f]+)", stopped)[1], 16) == rip,
            "Guest resumed after the missing console stop")
    print("QMP    no COM1, interrupts masked at the EFI halt")
