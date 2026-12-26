// monitor/tests/test_target.c  |  Drive the real command loop on a synthetic board.
//
// Process accepts a validated fixture but never executes its instructions.
// Only this port knows the saved register layout. See ../docs/program.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../hal/console.h"
#include "../buffers.h"
#include "../monitor.h"
#include "../target.h"

struct machine { const char *model; };
struct sample { uint8_t bank, accumulator; };

const struct program_target program_target = {
    .enabled = true, .machine = 0x8664, .subsystem = 1,
    .base = 0x40000000, .text_rva = 4096, .entry_alignment = 1
};

const struct surface *board_screen(const struct machine *state) {
    static const struct surface blank;
    (void)state;
    return &blank;
}
uint64_t board_free_pages(const struct machine *state) { (void)state; return 17; }
void board_status(const struct machine *state) { text(state->model); text("\r\n"); }
void cpu_banner(void) { text("TinyCPU"); }

static struct process_result parked;
static unsigned launches, inspections;

void cpu_registers(const struct cpu_diagnostics *copy) {
    if (!copy) { text("Live bank\r\n"); return; }
    assert(copy != &parked.diagnostic);
    struct sample regs;
    memcpy(&regs, copy->bytes, sizeof regs);
    text("Bank "); number(regs.bank, 10);
    text(" accumulator "); number(regs.accumulator, 10); text("\r\n");
    ++inspections;
}

void cpu_result(const struct process_result *event) {
    assert(event->outcome == EXITED && !event->status);
    text("TinyCPU done\r\n");
}

bool process_snapshot(const struct machine *state, struct process_result *out) {
    (void)state;
    if (parked.outcome != SUSPENDED) return false;
    *out = parked;
    return true;
}

struct process_result process_run(const struct machine *state, const uint8_t *code,
                                  size_t length, unsigned entry, struct program_streams streams) {
    (void)state;
    assert(code && entry < length && !streams.input);
    assert(buffer_append(streams.output, 'O'));
    assert(buffer_append(streams.diagnostics, 'D'));
    ++launches;
    inspections = 0;
    // Identical register bytes accompany opposite resume decisions.
    parked = (struct process_result){.outcome = SUSPENDED, .resumable = launches <= 2};
    const struct sample regs = {7, 91};
    memcpy(parked.diagnostic.bytes, &regs, sizeof regs);
    return parked;
}

struct process_result process_continue(const struct machine *state) {
    (void)state;
    assert(parked.outcome == SUSPENDED && parked.resumable && inspections == 2);
    parked = (struct process_result){};
    // Both exits carry the same opaque bytes. Only the portable loss flags
    // distinguish which destination the operator can save.
    struct process_result result = {
        .outcome = EXITED, .output_failed = launches == 2, .diagnostics_failed = launches == 1
    };
    memset(result.diagnostic.bytes, 0xff, sizeof result.diagnostic.bytes);
    return result;
}

bool process_abort(void) {
    assert(parked.outcome == SUSPENDED && !parked.resumable && inspections == 2);
    parked = (struct process_result){};
    return true;
}

static char transcript[4096];
void serial_write(uint8_t byte) {
    static size_t used;
    assert(used + 1 < sizeof transcript);
    transcript[used++] = byte;
}

static void artifact(const char *name, bool incomplete, uint8_t expected) {
    size_t length;
    uint8_t byte;
    buffer_id id = buffer_find(name);
    assert(!buffer_export(id, incomplete, &length) && length == 1);
    assert(buffer_read(id, 0, &byte) && byte == expected);
}

struct input console_read(void) {
    static const char *script =
        "STATUS\rREGS\r"
        "RUN IMG - A B\rREGS\rREGS\rCONT\r"
        "RUN IMG - C D\rREGS\rREGS\rCONT\r"
        "RUN IMG - E F\rREGS\rCONT\rREGS\rABORT\rREGS\r";
    if (*script) return (struct input){COM1, *script++};

    const char *sample = "Bank 7 accumulator 91";
    const char *expected[] = {
        "TinyCPU", "68 KiB", "TinyBoard", "Live bank",
        "BREAK  suspended", sample, sample, "Diagnostics incomplete", "TinyCPU done",
        "BREAK  suspended", sample, sample, "Output incomplete", "TinyCPU done",
        "Unsafe context  suspended", sample, "CONT refused Unsafe context", sample,
        "Aborted", "Live bank", NULL
    };
    const char *cursor = transcript;
    for (unsigned i = 0; expected[i]; ++i) {
        cursor = strstr(cursor, expected[i]);
        if (!cursor) fprintf(stderr, "Missing %s in:\n%s", expected[i], transcript);
        assert(cursor);
        cursor += strlen(expected[i]);
    }
    artifact("A", false, 'O'); artifact("B", true, 'D');
    artifact("C", true, 'O');  artifact("D", false, 'D');
    artifact("E", true, 'O');  artifact("F", true, 'D');
    assert(!buffer_drop(buffer_find("IMG")));
    puts("Alternate monitor presentation, continuation, stream completion and abort passed");
    exit(0);
}

// No device transfer or handoff should occur during this script.
const struct nvme_identity *board_disk_controller(const struct machine *state) { (void)state; abort(); }
uint16_t board_disk_requester(const struct machine *state) { (void)state; abort(); }
void cpu_print_driver_result(const struct process_result *event) { (void)event; abort(); }
struct process_result process_driver(const struct machine *s, enum nvme_operation mode, uint64_t lba) {
    (void)s; (void)mode; (void)lba; abort();
}
struct process_result process_test(const struct machine *s, enum fixture test, uintptr_t scratch) {
    (void)s; (void)test; (void)scratch; abort();
}
[[noreturn]] void stop(const char *reason) { (void)reason; abort(); }
[[noreturn]] void raw_handoff(const struct machine *s, uintptr_t page, uintptr_t entry) {
    (void)s; (void)page; (void)entry; abort();
}
int serial_read(void) { abort(); }
bool serial_write_data(uint8_t byte) { (void)byte; abort(); }
int serial_after_reset(void) { abort(); }

int main(int argc, char **argv) {
    assert(argc == 2);
    FILE *file = fopen(argv[1], "rb");
    assert(file && !buffer_create("IMG", "8K"));
    buffer_id id = buffer_find("IMG");
    assert(!buffer_begin(id, 1));
    for (int c; (c = fgetc(file)) != EOF;) assert(buffer_append(id, c));
    assert(!ferror(file) && !fclose(file) && buffer_finish(id, true));
    for (char name[] = "A"; name[0] <= 'F'; ++name[0]) assert(!buffer_create(name, "1"));
    static const struct handoff boot = {.stride = 1};
    static const struct machine board = {"TinyBoard"};
    monitor(&boot, &board);
}
