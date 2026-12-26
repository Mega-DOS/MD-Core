"""tools/check_screen.py  |  Compare actual Q35 pixels with the serial transcript.

Reconstruct the pinned 1280 by 800 display independently of the guest C
renderer. The two share only the font data. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from ast import literal_eval
from pathlib import Path
import re
import time

from check_guest import HELP, banner, check_status, physical, require
from screen import capture, save_screen


def font_rows():
    # Each named initializer starts with a printable ASCII literal. The C
    # compiler supplies zeroes for the remaining rows, as we do here.
    source = (Path(__file__).resolve().parents[1] / "monitor/font.h").read_text()
    font = {}
    for char, values in re.findall(r"\[('(?:\\.|.)')\] = \{([^}]+)\}", source):
        mask = bytes(int(n, 16) for n in values.split(", "))
        require(len(mask) <= 9 and max(mask) < 32, f"Bad glyph {char}")
        font[literal_eval(char)] = mask.ljust(9, b"\0")
    require(set(font) == set(map(chr, range(32, 127))) and len(set(font.values())) == 95,
            "Missing or indistinguishable printable characters")
    return font


def compare(port, path, transcript, draft=""):
    width, height = 1280, 800
    expected = bytearray(width * height * 3)
    font = font_rows()
    accent, foreground = bytes.fromhex("52f7cb"), bytes.fromhex("e0efff")

    # The monitor adds the edited command after each prompt on screen.
    # Wrap entire lines, then take the last 32, independent of the guest's
    # circular buffer. The fixed 88 by 32 grid starts at pixel (24, 16).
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
                        left = 24 + 14*x + 2 + 2*bit
                        top = 16 + 24*y + 2 + 2*row
                        for scan in (top, top + 1):
                            start = 3 * (width*scan + left)
                            expected[start:start+6] = ink * 2
    # Underline the cell after the prompt and any pending local input.
    top = 16 + 24*(len(visible)-1) + 20
    for scan in (top, top + 1):
        start = 3 * (width*scan + 24 + 14*len(visible[-1]))
        expected[start:start+42] = accent * 14

    # A serial prompt acknowledges the preceding paint. A keyboard edit
    # sends no bytes on COM1, so wait for the pixels themselves to agree.
    deadline = time.monotonic() + 2
    while True:
        w, h, actual = capture(port)
        require((w, h) == (width, height), f"Unexpected OVMF mode {w} x {h}")
        if expected == actual or not draft or time.monotonic() >= deadline:
            break
        time.sleep(0.01)
    save_screen(path, width, height, actual)
    if expected != actual:
        first = next(i for i, pair in enumerate(zip(expected, actual)) if pair[0] != pair[1])
        y, x = divmod(first // 3, width)
        raise RuntimeError(f"First different pixel at ({x}, {y}) in {path}")
    print(f"QMP    {width*height:,} pixels match COM1 and the cursor in {path.name}")


def check_screen(port, directory, supported):
    ready = banner(port)
    if supported:
        compare(port, directory / "first-prompt.png", ready)
        # Follow the worked example in display/docs. On this pinned guest
        # the star's first lit dot is a BGRx word at (30, 92).
        dot, = physical(port, 0x80000000 + 4 * (92 * 1280 + 30), "w")
        require(dot == 0x0052f7cb, f"First star pixel in video RAM was {dot:08X}")
    help_text = port.line(b"helx\bp").decode()
    require(help_text == HELP, "Bad HELP with VGA present")
    status = port.line(b"STATUS").decode()
    check_status(port, ready, status, 1280 * 800 * 4 if supported else 0)
    if not supported:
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
