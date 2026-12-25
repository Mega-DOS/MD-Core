// monitor/monitor.c  |  Turn serial and keyboard input into monitor commands.
//
// The monitor runs with kernel privileges. Keep raw input separate from
// dispatch and limit byte edits to scratch RAM. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "monitor.h"
#include "stream.h"
#include "font.h"

// Static storage starts zeroed. A null data pointer selects COM1.
// The separate scratch page is the only RAM that PEEK and POKE expose.
static struct stream console;
static struct terminal display;
alignas(PAGE) static uint8_t scratch[PAGE];
static const char hex[] = "0123456789ABCDEF";

// Fan out only human-readable output. Raw streams (including future
// artifact frames) know nothing about this terminal or its cursor.
static void character(uint8_t byte) {
    terminal_put(&display, byte, false);
    put_byte(&console, byte);
}

static void text(const char *s) {
    while (*s) character(*s++);
}

// Keep the two editors separate all the way down to CR/LF handling.
// Otherwise a Return or a Backspace from one console could submit or
// change a privileged command that somebody started on the other.
struct line {
    char data[80];
    unsigned used;
    bool invalid, cr;
};
static struct line lines[2];

static void preview(void) {
    terminal_present(&display, lines[KEYBOARD].data, lines[KEYBOARD].used);
}

static void prompt(void) {
    terminal_put(&display, '*', true);
    // Publish the screen before COM1 signals readiness. A host that sees
    // the star can capture the completed reply without a timing guess.
    preview();
    put_byte(&console, '*');
}

static void number(uint64_t value, unsigned base) {
    // Only base 10 and 16 reach here. A 64-bit unsigned value needs at
    // most 20 decimal digits. Division yields the least significant first.
    char digits[20];
    unsigned n = 0;
    do {
        digits[n++] = hex[value % base];
        value /= base;
    } while (value);
    while (n) character(digits[--n]);
}

static void bytes(const uint8_t *p, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        character(hex[p[i] >> 4]);
        character(hex[p[i] & 15]);
    }
    text("\r\n");
}

static void report(const struct handoff *boot, const struct machine *state) {
    text("Q35  RAM pages "); number(RAM_BYTES / PAGE, 10);
    text("  conventional "); number(state->free_pages, 10);
    text("  image "); number(state->image_pages, 10);
    text("  retained "); number(RAM_BYTES / PAGE - state->image_pages - state->free_pages, 10);
    text("\r\nCR3 "); number(state->cr3, 16);
    text("  tables "); number(state->tables, 10);
    text("  stack "); number(STACK_BYTES, 10);
    text("  COM1 IRQs "); number(serial_interrupts(), 10);
    text("\r\nNVMe BAR "); number(state->nvme_bar, 16);
    text("  CC "); number(state->nvme_cc, 16);
    text(" -> 0  PCI "); number(state->pci_before, 16);
    text(" -> "); number(state->pci_after, 16);
    text("\r\nUEFI BootCurrent ");
    if (boot->have_current) number(boot->boot_current, 16);
    else text("absent");
    text("  image "); number(boot->image, 16);
    text("  map entries "); number(boot->map_bytes / boot->stride, 10);
    text("\r\nPhysical scratch "); number((uintptr_t)scratch, 16);
    text("-"); number((uintptr_t)scratch + sizeof scratch - 1, 16);
    text("\r\n");
}

static void registers(void) {
    struct registers r;
    read_registers(&r);
    text("Monitor  CS "); number(r.cs, 16);
    text("  RSP "); number(r.rsp, 16);
    text("  CR0 "); number(r.cr0, 16);
    text("  CR3 "); number(r.cr3, 16);
    text("  CR4 "); number(r.cr4, 16);
    text("\r\n");
}

// Calling firmware again here would cross a boundary we left permanently
// in boot/loader.c. Decode the saved copy using the kernel-checked stride.
static void memory_map(const struct handoff *boot) {
    text("GPT disk GUID (raw) "); bytes(boot->disk_guid, sizeof boot->disk_guid);
    text("Device path "); bytes(boot->device, boot->device_bytes);
    text("File path "); bytes(boot->file, boot->file_bytes);
    text("UEFI type  physical base  pages  attributes (hex)\r\n");
    for (size_t i = 0; i < boot->map_bytes; i += boot->stride) {
        struct region d;
        __builtin_memcpy(&d, boot->map + i, sizeof d);
        number(d.type, 16); text("  "); number(d.base, 16);
        text("  "); number(d.pages, 16); text("  "); number(d.attributes, 16);
        text("\r\n");
    }
}

static bool parse_hex(const char *s, uintptr_t *out) {
    uintptr_t result = 0;
    if (!s || !*s) return false;
    while (*s) {
        unsigned digit;
        if (*s >= '0' && *s <= '9') digit = *s - '0';
        else if (*s >= 'A' && *s <= 'F') digit = *s - 'A' + 10;
        else return false;
        // Reject before shifting in another digit. A wrapped address
        // could otherwise look like a perfectly valid scratch address.
        if (result > UINTPTR_MAX / 16) return false;
        result = result * 16 + digit;
        ++s;
    }
    *out = result;
    return true;
}

static void memory(const char *address, const char *value) {
    uintptr_t pa, byte;
    if (!parse_hex(address, &pa) || (value && (!parse_hex(value, &byte) || byte > 255))) {
        text("Expected hexadecimal address and byte\r\n");
        return;
    }
    // An address below scratch wraps to a large unsigned index and fails
    // the same bounds check. Form a pointer only after validating the index.
    // No operator-supplied address is ever dereferenced directly.
    uintptr_t offset = pa - (uintptr_t)scratch;
    if (offset >= sizeof scratch) {
        text("Outside physical scratch. See STATUS\r\n");
        return;
    }
    if (value) scratch[offset] = byte;
    text("Physical "); number(pa, 16); text("  "); bytes(scratch + offset, 1);
}

static bool equal(const char *s, const char *command) {
    while (*s && *s == *command) { ++s; ++command; }
    return *s == *command;
}

static void test_failure(void) {
    // Real short write, private to the test. Keep the guard byte intact.
    uint8_t storage[2] = {0, 0xaa};
    struct stream out = {.data = storage, .capacity = 1};
    if (put_byte(&out, 'A') && !put_byte(&out, 'B') && out.failed &&
        out.length == 1 && storage[0] == 'A' && storage[1] == 0xaa)
        text("FAIL  expected test failure\r\n");
    else
        text("FAIL  unexpected stream behavior\r\n");
}

static void command(char *line, const struct handoff *boot, const struct machine *state) {
    // Split the private line in place. Three tokens cover POKE address byte.
    // Reject extra input before dispatch so a malformed write has no effect.
    char *word[3];
    unsigned count = 0;
    while (*line) {
        if (*line == ' ') { ++line; continue; }
        if (count == 3) { text("Too many arguments\r\n"); return; }
        word[count++] = line;
        while (*line && *line != ' ') ++line;
        if (*line) *line++ = 0;
    }
    if (!count) return;
    const char *op = word[0];
    if (count == 1 && equal(op, "HELP")) {
        text("HELP  TEST FAIL  STATUS  REGS  MAP\r\n"
             "PEEK address  POKE address byte  (hex, physical scratch in STATUS)\r\n");
    } else if (count == 2 && equal(op, "TEST") && equal(word[1], "FAIL")) test_failure();
    else if (count == 1 && equal(op, "STATUS")) report(boot, state);
    else if (count == 1 && equal(op, "REGS")) registers();
    else if (count == 1 && equal(op, "MAP")) memory_map(boot);
    else if (count == 2 && equal(op, "PEEK")) memory(word[1], NULL);
    else if (count == 3 && equal(op, "POKE")) memory(word[1], word[2]);
    else if (equal(op, "RUN")) text("RUN requires process isolation and preemption\r\n");
    else text("Unknown command or arguments. Try HELP\r\n");
}

static void edit(struct line *line, int byte) {
    if (byte == 8 || byte == 127) {
        if (line->used) --line->used;
    } else if (byte < 32 || byte > 126 || line->used == sizeof line->data - 1) {
        // A lost scan byte, invalid character or overflow spoils the entire
        // command. Backspace must never make a plausible suffix runnable.
        line->invalid = true;
    } else {
        line->data[line->used++] = byte >= 'a' && byte <= 'z' ? byte - 32 : byte;
    }
}

static void submit(struct line *line, const struct handoff *boot, const struct machine *state) {
    if (line->invalid) {
        text("Invalid command line\r\n");
        return;
    }
    // Commit the edited command to the screen before command splits it
    // in place. Neither input path adds typing to the serial reply.
    line->data[line->used] = 0;
    for (unsigned i = 0; i < line->used; ++i) terminal_put(&display, line->data[i], true);
    terminal_put(&display, '\r', false);
    terminal_put(&display, '\n', false);
    command(line->data, boot, state);
}

[[noreturn]] void monitor(const struct handoff *boot, const struct machine *state) {
    terminal_init(&display, &state->screen, &monitor_font, 0xe0efff, 0x52f7cb, 0x000000);
    text("\r\nMEGA-DOS MACHINE MONITOR 0.1  x86-64  ");
    number(state->free_pages * 4, 10);
    text(" KiB conventional\r\n4 KiB scratch  COM1  BREAK armed\r\n");
    prompt();
    for (;;) {
        struct input input = console_read();
        struct line *line = &lines[input.source];
        int byte = input.byte;
        // Only the next byte from THIS device can complete a CR LF pair.
        bool skip = line->cr && byte == '\n';
        line->cr = byte == '\r';
        if (skip) continue;
        if (input.source == COM1 && byte < 0) {
            // Physical BREAK is a global request for a fresh prompt.
            // An ordinary UART error affects only the serial editor.
            if (byte == SERIAL_BREAK) {
                lines[KEYBOARD].used = 0;
                lines[KEYBOARD].cr = lines[KEYBOARD].invalid = false;
            }
            text(byte == SERIAL_BREAK ? "BREAK\r\n" : "Serial error\r\n");
        } else if (line->cr || byte == '\n') {
            submit(line, boot, state);
        } else {
            edit(line, byte);
            if (input.source == KEYBOARD) preview();
            continue;
        }
        line->used = 0;
        line->invalid = false;
        prompt();
    }
}
