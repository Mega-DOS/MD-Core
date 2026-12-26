// display/tests/test_display.c  |  Exercise display boundaries on the host.
//
// Substitute an array for video RAM and a byte buffer for COM1. Run the
// same validator, renderer and stream writer as the guest. See ../docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../../microkernel/process.h"
#include "../../monitor/stream.h"
#include "../../monitor/monitor.h"
#include "../text.h"
#include "../../hal/hal.h"

static void modes(void) {
    struct machine board = {.ecam = {0xe0000000, 0x10000000},
                            .video_bar = 0x80000000, .nvme_bar = 0x800000000, .nvme_bytes = 4 * PAGE};
    // Three rows of 14 visible pixels. The first two include two extra
    // pixels each. The final visible pixel ends at byte 184, exclusively.
    const struct video_mode good = {
        .base = board.video_bar, .bytes = 184, .width = 14, .height = 3, .stride = 16
    };
    struct video_mode v = good;
    assert(video_span(&v, &board) == 184);
    board.ecam = (struct span){board.video_bar, 0x10000000};
    assert(!video_span(&v, &board));
    board.ecam.base = 0xe0000000;
    v.height = 1;
    v.bytes = v.width * sizeof(uint32_t);
    assert(video_span(&v, &board) == v.bytes);
    v = good;
    v.format = 1;
    v.bytes = VGA_BYTES;
    assert(video_span(&v, &board) == 184);
    v.bytes = 183;
    assert(!video_span(&v, &board));
    v.bytes = VGA_BYTES + 1;
    assert(!video_span(&v, &board));
    v = good;
    v.format = 2;
    assert(!video_span(&v, &board));
    v.format = 3;
    assert(!video_span(&v, &board));
    v = good;
    v.stride = 13;
    assert(!video_span(&v, &board));
    v.width = 0;
    assert(!video_span(&v, &board));
    v = good;
    v.height = 0;
    assert(!video_span(&v, &board));
    v.height = v.stride = UINT32_MAX;
    assert(!video_span(&v, &board));
    v = good;
    v.base = UINT64_MAX - 3;
    assert(!video_span(&v, &board));
    v.base = board.video_bar = PAGE;
    assert(!video_span(&v, &board));
    v.base = board.video_bar = 0x80001000;
    assert(!video_span(&v, &board));
    board.video_bar = good.base;
    board.ecam.base = 0xb0000000;
    v = (struct video_mode){.base=0xc0000000, .bytes=1920000, .width=800, .height=600,
                            .stride=800, .format=1};
    board.video_bar = v.base;
    assert(video_span(&v, &board) == 1920000);
    board.video_bar = 0xd0000000;
    assert(!video_span(&v, &board));
    v.base = board.video_bar;
    assert(video_span(&v, &board) == 1920000);
    board.nvme_bar = v.base - PAGE;
    assert(!video_span(&v, &board));
    board.nvme_bar = v.base - 4 * PAGE;
    assert(video_span(&v, &board) == 1920000);
    board.nvme_bytes = 8 * PAGE;
    assert(!video_span(&v, &board));
    board.nvme_bytes = 4 * PAGE;
    board.nvme_bar = 0x800000000;
    v.base = board.video_bar = 0xbf000000;
    assert(!video_span(&v, &board));
    v.base = board.video_bar = 0xfe000000;
    assert(!video_span(&v, &board));
    v.base = board.video_bar = 0xff000000;
    assert(!video_span(&v, &board));
    board.video_bar = good.base;
    board.nvme_bar = good.base + PAGE;
    assert(!video_span(&good, &board));
}

static void pixels(bool red_first) {
    // Two columns by two lines, with three sentinel pixels after each
    // scan line. These letters use opposite corners of the bitmap.
    static const struct font font = {.rows = {['A'] = {16}, ['B'] = {[8] = 1}}};
    enum { WIDTH = CELL_W * 2, STRIDE = WIDTH + 3, HEIGHT = CELL_H * 2 };
    uint32_t storage[2 + HEIGHT * STRIDE];
    memset(storage, 0xff, sizeof storage);
    uint32_t *p = storage + 1;
    struct surface screen = {p, WIDTH, HEIGHT, STRIDE, red_first};
    struct terminal t;
    terminal_init(&t, &screen, &font, 0x123456, 0xffaa00, 0x070707);
    uint32_t ink = red_first ? 0x563412 : 0x123456;
    uint32_t accent = red_first ? 0x00aaff : 0xffaa00;
    terminal_put(&t, 'A', false);
    terminal_present(&t, NULL, 0);
    assert(p[STRIDE + 1] == ink && p[10*STRIDE + CELL_W] == accent);

    terminal_put(&t, 'B', true);
    terminal_put(&t, '\r', false);
    terminal_put(&t, '\n', false);
    terminal_present(&t, NULL, 0);
    assert(p[STRIDE + 1] == ink && p[10*STRIDE + CELL_W] == 0x070707);
    assert(p[9*STRIDE + CELL_W + 5] == accent);
    // Fill the second line, then let the third letter force a scroll.
    terminal_put(&t, 'B', false);
    terminal_put(&t, 'A', true);
    terminal_put(&t, 'A', false);
    terminal_present(&t, NULL, 0);
    assert(p[9*STRIDE + 5] == ink && p[STRIDE + CELL_W + 1] == accent);
    assert(p[(CELL_H+1)*STRIDE + 1] == ink && p[STRIDE + 1] == 0x070707);
    terminal_clear(&t);
    assert(storage[0] == UINT32_MAX && p[HEIGHT*STRIDE] == UINT32_MAX);
    for (unsigned y = 0; y < HEIGHT; ++y)
        for (unsigned x = 0; x < STRIDE; ++x)
            assert(p[y*STRIDE + x] == (x < WIDTH ? 0x070707 : UINT32_MAX));

    // No complete cell fits. Even initialization must leave pixels alone.
    screen.width = CELL_W - 1;
    terminal_init(&t, &screen, &font, 1, 2, 3);
    terminal_put(&t, 'A', false);
    terminal_present(&t, NULL, 0);
    assert(p[0] == 0x070707);
}

// Exercise the actual command loop too. 80 columns fit the banner without
// wrapping. Six rows leave room for a second prompt without scrolling.
enum { LINE = 80 * CELL_W * CELL_H };
static uint32_t screen[6 * LINE];
static uint8_t wire[512];
static unsigned sent;

void serial_write(uint8_t byte) {
    assert(sent < sizeof wire);
    wire[sent++] = byte;
}

// This host test exercises display and command echo only. The live Q35
// checks own Process behavior, so these declarations keep its HAL absent.
struct process_result process_driver(const struct machine *s, enum nvme_operation mode, uint64_t lba) {
    (void)s; (void)mode; (void)lba; abort();
}
[[noreturn]] void stop(const char *reason) { (void)reason; abort(); }
bool process_snapshot(const struct machine *s, struct process_result *out) {
    (void)s; (void)out; return false;
}
[[noreturn]] void raw_handoff(const struct machine *s, uintptr_t page, uintptr_t entry) {
    (void)s; (void)page; (void)entry; abort();
}
bool process_abort(void) { abort(); }
struct process_result process_continue(const struct machine *s) { (void)s; abort(); }
struct process_result process_run(const struct machine *s, const uint8_t *code,
                                  size_t length, unsigned entry, struct program_streams streams) {
    (void)s; (void)code; (void)length; (void)entry; (void)streams; abort();
}
struct process_result process_test(const struct machine *s, enum fixture test, uintptr_t scratch) {
    (void)s; (void)test; (void)scratch; abort();
}
uint64_t serial_interrupts(void) { abort(); }
int serial_read(void) { abort(); }
bool serial_write_data(uint8_t byte) { (void)byte; abort(); }
int serial_after_reset(void) { abort(); }
void read_registers(struct registers *regs) { (void)regs; abort(); }

struct input console_read(void) {
    static uint32_t before[6 * LINE];
    static unsigned first;
    if (!first) {
        // The guest has presented its first prompt. Write every value
        // through the raw COM1 path, then submit an empty command. That
        // second prompt also flushes any wrongly buffered display text.
        assert(sent && wire[sent - 1] == '*');
        first = sent;
        memcpy(before, screen, sizeof screen);
        struct stream serial = {};
        for (unsigned i = 0; i < 256; ++i) assert(put_byte(&serial, i));
        return (struct input){COM1, '\r'};
    }
    assert(sent == first + 257 && wire[sent - 1] == '*');
    for (unsigned i = 0; i < 256; ++i) assert(wire[first + i] == i);
    // Only the cursor left the first prompt. The new prompt with its
    // underline must look exactly like the old one, one line lower.
    memcpy(before + 4*LINE, before + 3*LINE, LINE * sizeof *screen);
    unsigned underline = 3*LINE + 10*80*CELL_W + CELL_W;
    memset(before + underline, 0, CELL_W * sizeof *screen);
    assert(!memcmp(screen, before, sizeof screen));
    puts("Display bounds, RGB/BGR, padding, cursor, wrap, scroll and raw streams passed");
    exit(0);
}

int main(void) {
    modes();
    pixels(false);
    pixels(true);
    static const struct handoff boot;
    struct machine state = {.screen = {screen, 80*CELL_W, 6*CELL_H, 80*CELL_W, false}};
    monitor(&boot, &state);
}
