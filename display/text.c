// display/text.c  |  Turn lines of text into stores to a linear framebuffer.
//
// Write only visible pixels. Keep text in ordinary RAM so a long reply
// can scroll several times before we draw it. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "text.h"

static uint32_t pack(uint32_t rgb, bool red_first) {
    // Our little-endian CPU stores the least significant byte first.
    // For BGRx, 0xRRGGBB already puts blue there. RGBx needs a swap.
    if (!red_first) return rgb & 0xffffff;
    return ((rgb & 255) << 16) | (rgb & 0xff00) | ((rgb >> 16) & 255);
}

void terminal_clear(struct terminal *t) {
    const struct surface *s = t->screen;
    if (!s) return;
    // Step by stride to get to each row but stop at its visible edge.
    // Padding and the tail of the last mapped page belong to the caller.
    for (unsigned y = 0; y < s->height; ++y)
        for (unsigned x = 0; x < s->width; ++x)
            s->pixels[(uintptr_t)y * s->stride + x] = t->background;
    t->first = t->x = t->y = 0;
    for (unsigned y = 0; y < t->rows; ++y)
        for (unsigned x = 0; x < t->columns; ++x)
            t->cells[y][x] = t->painted[y][x] = ' ';
}

void terminal_init(struct terminal *t, const struct surface *s, const struct font *font,
                   uint32_t foreground, uint32_t accent, uint32_t background) {
    t->screen = 0;
    if (!s || !s->pixels || !font || s->width < CELL_W || s->height < CELL_H
        || s->width > s->stride) return;
    t->screen = s;
    t->font = font;
    t->foreground = pack(foreground, s->red_first);
    t->accent = pack(accent, s->red_first);
    t->background = pack(background, s->red_first);
    // Double the bitmap when a full 80 by 25 console will still fit.
    // Truncate to whole cells first. Center the result in the spare pixels.
    t->scale = s->width >= 80*CELL_W*2 && s->height >= 25*CELL_H*2 ? 2 : 1;
    t->columns = s->width / (CELL_W * t->scale);
    t->rows = s->height / (CELL_H * t->scale);
    if (t->columns > COLUMNS) t->columns = COLUMNS;
    if (t->rows > ROWS) t->rows = ROWS;
    t->left = (s->width - t->columns * CELL_W * t->scale) / 2;
    t->top = (s->height - t->rows * CELL_H * t->scale) / 2;
    terminal_clear(t);
}

static void advance(struct terminal *t) {
    if (t->y + 1 < t->rows) {
        ++t->y;
        return;
    }
    // The top line falls off. Reuse that same slot for the new bottom
    // line, then move the logical top one slot forward (a circular buffer).
    for (unsigned i = 0; i < t->columns; ++i) t->cells[t->first][i] = ' ';
    t->first = (t->first + 1) % t->rows;
}

void terminal_put(struct terminal *t, uint8_t byte, bool accent) {
    if (!t->screen) return;
    if (byte == '\r') t->x = 0;
    else if (byte == '\n') advance(t);
    else if (byte >= ' ' && byte <= '~') {
        // Wait for the next printable character to wrap. An exact-width
        // line followed by CR LF must advance just once.
        if (t->x == t->columns) {
            t->x = 0;
            advance(t);
        }
        unsigned row = (t->first + t->y) % t->rows;
        t->cells[row][t->x++] = byte | (accent ? 0x80 : 0);
    }
}

static void draw(const struct terminal *t, unsigned x, unsigned y, uint8_t cell, bool cursor) {
    const struct surface *s = t->screen;
    const uint8_t *glyph = t->font->rows[cell & 127];
    uint32_t ink = cell & 128 ? t->accent : t->foreground;
    unsigned left = t->left + x * CELL_W * t->scale;
    unsigned top = t->top + y * CELL_H * t->scale;
    for (unsigned line = 0; line < CELL_H * t->scale; ++line) {
        // Bitmap row zero begins one pixel below the top of a cell.
        // The five bits run left to right from bit 4 down to bit 0.
        unsigned row = line / t->scale;
        unsigned bits = row >= 1 && row <= 9 ? glyph[row - 1] : 0;
        volatile uint32_t *out = s->pixels + (uintptr_t)(top + line) * s->stride + left;
        for (unsigned col = 0; col < CELL_W * t->scale; ++col) {
            unsigned mask = 0x20u >> (col / t->scale);
            uint32_t pixel = bits & mask ? ink : t->background;
            out[col] = cursor && row == 10 ? t->accent : pixel;
        }
    }
}

void terminal_present(struct terminal *t, const char *pending, unsigned length) {
    if (!t->screen) return;
    // Preview the local draft over the end of the prompt. A serial command
    // can use the same row, scroll, and then restore the draft elsewhere.
    // On a narrow surface show the most recent characters and the cursor.
    unsigned room = t->x < t->columns ? t->columns - t->x - 1 : 0;
    if (length > room) {
        pending += length - room;
        length = room;
    }
    for (unsigned y = 0; y < t->rows; ++y) {
        unsigned row = (t->first + y) % t->rows;
        for (unsigned x = 0; x < t->columns; ++x) {
            uint8_t cell = t->cells[row][x];
            if (y == t->y && x >= t->x && x - t->x < length)
                cell = pending[x - t->x] | 0x80;
            bool cursor = x == t->x + length && y == t->y;
            if (!cursor && cell == t->painted[y][x]) continue;
            draw(t, x, y, cell, cursor);
            // Zero cannot encode a printable cell. Force a repaint under
            // the old cursor when it moves, even if the text did not change.
            t->painted[y][x] = cursor ? 0 : cell;
        }
    }
}
