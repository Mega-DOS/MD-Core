# Follow the star from a byte to a pixel

*Co-authored by Mega-DOS contributors and OpenAI Codex.*

[Context map](../../CONTEXT-MAP.md) · [Previous · The command loop](../../monitor/docs/README.md)

Run `make display` at the repository root. Open `.build/live.png`, type
`HELP` at the serial prompt and look again. QEMU captured those pixels
from the guest's video memory. The host supplies no font.

## Who owns the screen?

1. The [loader](../../boot/docs/README.md#where-the-screen-description-comes-from)
   asks firmware about the current graphics mode. It copies numbers while
   the firmware's tables still exist.
2. The [HAL](../../hal/docs/README.md#which-video-pages-are-safe) checks the
   device and maps the [linear framebuffer](../../hal/GLOSSARY.md). It
   supplies a [surface](../surface.h) with a pixel pointer and geometry.
3. The [monitor](../../monitor/monitor.c) uses the [Stage 0 font](../font.h)
   with its own colors and [terminal](../text.h).
   A future console service can supply its own under a separate grant.
   The [renderer](../text.c) has no firmware, PCI or serial calls.

If COM1 is absent, [firmware draws the error](../../boot/docs/README.md#when-the-serial-console-is-missing)
before the monitor exists. Its ink and background differ so the stop
cannot be mistaken for a command line.

## How do you draw a star?

Find `['*']` in the font. Each byte describes one row of five dots.
Read the low five bits from left to right. A one selects ink. A zero
selects the background. Omitted rows are zero.

```text
00   00000   .....
04   00100   ..#..
15   10101   #.#.#
0E   01110   .###.
15   10101   #.#.#
04   00100   ..#..
```

Each cell has space for a 5 × 9 bitmap, borders and a cursor. At 1280 × 800
the renderer doubles the 7 × 12 cell to 14 × 24 pixels. An 88 × 32 grid
then leaves 24 pixels on each side and 16 above and below.

Follow the **first** prompt in [`prompt`](../../monitor/monitor.c).
A blank line and two banner lines put the star in column 0, row 3,
counting from zero. Its cell begins at (24, 88). The top lit dot sits
three units across and two down, including the one-unit border. Doubling
both distances puts its upper-left pixel at **(30, 92)**.

In [`draw`](../text.c), the index is `y * stride + x`. With 1280 pixels
per scan line that gives 117,790. A pointer to a 32-bit pixel advances
four bytes per step. The CPU therefore writes 471,160 bytes past the
framebuffer base. The `volatile` qualifier tells the compiler that each
store has an observable effect. The HAL sets the page permissions and
cache flags separately.

With UTM 5.0.9's OVMF the same star appears in an 800 × 600 mode.
The cell stays 7 × 12. The 88 × 32 grid occupies 616 × 384 pixels,
so its origin is (92, 108). Row 3 starts at y = 144. The dot at
**(95, 146)** is pixel 116,895 at byte offset 467,580.

| OVMF pair | PCI BAR0 | Mode and stride | Scale | Grid origin | Mapped pages |
| --- | --- | --- | --- | --- | --- |
| Reference | `80000000` | 1280 × 800, 1280 | 2 | (24, 16) | 1,000 |
| UTM | `C0000000` | 800 × 600, 800 | 1 | (92, 108) | 469 |

These are measured results. Both PCI windows are 16 MiB. The
[guest test](../../tools/check_screen.py) reads the active VGA registers
and PCI BARs through QMP, checks them against the screen dump and
`STATUS`, and reads the first dot directly from video RAM. In both
captures its BGRx word was `0052F7CB`. The [page walk](../../tools/check_guest.py)
independently counts the mapped pages through the last visible byte.

## What moves when the screen fills?

`terminal_put` records one character in ordinary RAM. Carriage return
moves to column zero. Line feed advances one row. When you fill the
last column, the renderer waits for another printable character before
wrapping. A following carriage return and line feed can then end the
line without inserting a blank row.

Try `MAP`. Every time a line scrolls off the top, `advance` clears
that line and reuses it at the bottom. The index `first` tells us
which stored line belongs at the top now. Two arrays of 88 × 32 bytes
cost 5,632 bytes together. One records the current text and accent
bit. The other remembers the last screen in display order.

At each prompt and local keystroke `terminal_present` overlays any
[unfinished line](../../monitor/docs/README.md#two-inputs-at-one-prompt)
without changing the saved text. It compares this view with the previous
screen and paints changed cells. It marks the cursor cell for repaint so the underline can move
without leaving a trail. When a command completes, the monitor sends the final star over COM1.
This ordering gives the [host tests](../../tools/check_screen.py) a
reliable point to capture the display.

## Try the boundary cases

- `make test-display` runs the [host checks](../tests/test_display.c).
  An array stands in for video memory. Extra pixels after every row
  must survive clearing, drawing and scrolling. A simulated UART carries
  every byte value while the monitor is active.
- `make test` also checks the [running guest](../../tools/docs/README.md#how-to-check-the-display).
  Open `.build/first-prompt.png` to see the star. Compare `.build/monitor.png`,
  `.build/scroll.png` and `.build/after-scroll.png` to see a command before
  and after scrolling.
