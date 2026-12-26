// display/text.h  |  Draw fixed-width text on a caller's pixel surface.
//
// Each caller owns its screen, font and terminal. No device discovery,
// memory allocation or firmware dependency. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "surface.h"

// A 5 by 9 bitmap fits in a 7 by 12 cell with room for descenders,
// separation between letters and an underline cursor.
enum { CELL_W = 7, CELL_H = 12, COLUMNS = 88, ROWS = 32 };
struct font { uint8_t rows[128][9]; };

// A cell leaves one blank dot above and to the left of the glyph.
// Within the bitmap, bit 4 is the leftmost dot and bit 0 the rightmost.
static inline bool glyph_dot(const uint8_t *glyph, unsigned row, unsigned col) {
    return row >= 1 && row <= 9 && col >= 1 && col <= 5
        && (glyph[row - 1] & (1u << (5 - col)));
}

struct terminal {
    const struct surface *screen;
    const struct font *font;
    uint32_t foreground, accent, background;
    unsigned scale, left, top, columns, rows, x, y, first;
    // Seven bits hold printable ASCII. The high bit selects the accent.
    // Keep a copy of what we painted so we never read from video memory.
    uint8_t cells[ROWS][COLUMNS], painted[ROWS][COLUMNS];
};

// Colors are 0xRRGGBB. The caller keeps the checked surface and font
// alive for this terminal. A null screen disables all subsequent output.
void terminal_init(struct terminal *t, const struct surface *screen, const struct font *font,
                   uint32_t foreground, uint32_t accent, uint32_t background);
void terminal_clear(struct terminal *t);
void terminal_put(struct terminal *t, uint8_t byte, bool accent);
// A pending edit is visible only for this repaint. It never enters the
// saved lines until the monitor commits it with terminal_put.
void terminal_present(struct terminal *t, const char *pending, unsigned length);
