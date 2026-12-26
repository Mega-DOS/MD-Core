// monitor/monitor.c  |  Turn serial and keyboard input into monitor commands.
//
// The monitor runs with kernel privileges. Keep raw input separate from
// dispatch and limit byte edits to scratch RAM. Decode the x64 copy
// only for display. See docs/README.md and ../hal/docs/user.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "monitor.h"
#include "../microkernel/process.h"
#include "diagnostics.h"
#include "buffers.h"
#include "hex.h"
#include "program.h"
#include "disk.h"
#include "transfer.h"
#include "stream.h"
#include "font.h"

// Static storage starts zeroed. A null data pointer selects COM1.
// Physical PEEK and POKE stay inside scratch. Named reads use buffer IDs.
static struct stream console;
static struct terminal display;
alignas(PAGE) static uint8_t scratch[PAGE];
static const char hex[] = "0123456789ABCDEF";

// Fan out only human-readable output. Raw artifact frames bypass both
// this function and the terminal cursor.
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

static void hex_byte(uint8_t byte) {
    character(hex[byte >> 4]);
    character(hex[byte & 15]);
}

static void bytes(const uint8_t *p, size_t count) {
    for (size_t i = 0; i < count; ++i) hex_byte(p[i]);
    text("\r\n");
}

static void pool_status(void) {
    // These pages are already included in the linked image. Creating a
    // buffer charges the pool, never the firmware's conventional count.
    text("Buffer RAM "); number(buffer_free_bytes(), 10);
    text(" / "); number(POOL_BYTES, 10);
    text(" bytes free in image (4 KiB pages)\r\n");
}

static void denied(const char *label, const struct dma_fault *fault) {
    text(label); number(fault->address, 16);
    text("  fault "); number(fault->info, 16);
    text("  4 KiB intact\r\n");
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
    // The HAL checked these records before we got control. Display the
    // evidence without mapping device registers or repeating a transfer.
    const struct dma_proof *dma = &state->dma;
    text("\r\nVT-d root "); number(dma->root, 16);
    text("  requester "); number(dma->requester, 16);
    text("  RAM mappings cleared\r\nIdentify "); text(dma->serial);
    text("  allowed write "); number(dma->answer, 16); text("\r\n");
    denied("Outside buffer ", &dma->outside);
    denied("After revoke   ", &dma->revoked);
    text("UEFI BootCurrent ");
    if (boot->have_current) number(boot->boot_current, 16);
    else text("absent");
    text("  image "); number(boot->image, 16);
    text("  map entries "); number(boot->map_bytes / boot->stride, 10);
    text("\r\nPhysical scratch "); number((uintptr_t)scratch, 16);
    text("-"); number((uintptr_t)scratch + sizeof scratch - 1, 16);
    text("\r\n");
    pool_status();
}

static void registers(const struct machine *state) {
    struct process_result saved;
    if (process_snapshot(state, &saved)) {
        const struct x64_diagnostics view = x64_decode(&saved.diagnostic);
        text("User CS "); number(view.cs, 16);
        text("  RIP "); number(view.rip, 16);
        text("  RSP "); number(view.rsp, 16);
        text("  RAX "); number(view.rax, 16);
        text("\r\nRBX "); number(view.rbx, 16);
        text("  RCX "); number(view.rcx, 16);
        text("  RDX "); number(view.rdx, 16);
        text("  FLAGS "); number(view.flags, 16); text("\r\n");
        return;
    }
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

static bool scratch_offset(uintptr_t pa, uintptr_t *offset) {
    // PEEK, POKE and EXAM all use this gate. An address below scratch
    // wraps to a large unsigned index and fails the same bounds check.
    // No operator-supplied address is ever dereferenced directly.
    *offset = pa - (uintptr_t)scratch;
    if (*offset < sizeof scratch) return true;
    text("Outside physical scratch. See STATUS\r\n");
    return false;
}

static void place(const char *name, const char *address) {
    uintptr_t origin = (uintptr_t)scratch;
    size_t length;
    if (address && !parse_hex(address, &origin)) {
        text("PLACE refused Expected hexadecimal address\r\n");
        return;
    }
    const char *error = buffer_place(buffer_find(name), scratch, origin, &length);
    if (error) {
        text("PLACE refused "); text(error); text("\r\n");
        return;
    }
    // A successful placement always contains at least one byte.
    text("Placed "); number(origin, 16); character('-'); number(origin + (length - 1), 16);
    text("  "); number(length, 10); text(" bytes\r\n");
}

static void memory(const char *address, const char *value) {
    uintptr_t pa, byte, offset;
    if (!parse_hex(address, &pa) || (value && (!parse_hex(value, &byte) || byte > 255))) {
        text("Expected hexadecimal address and byte\r\n");
        return;
    }
    if (!scratch_offset(pa, &offset)) return;
    if (value) scratch[offset] = byte;
    text("Physical "); number(pa, 16); text("  "); bytes(scratch + offset, 1);
}

static bool equal(const char *s, const char *command) {
    while (*s && *s == *command) { ++s; ++command; }
    return *s == *command;
}

static void buffer_result(const char *error) {
    text(error ? error : "OK");
    text("\r\n");
}

static void column(size_t value) {
    // Right-align the decimal counts so unused capacity is easy to spot.
    unsigned digits = 1;
    for (size_t n = value; n >= 10; n /= 10) ++digits;
    for (; digits < 10; ++digits) character(' ');
    number(value, 10);
}

static void inventory(void) {
    text("NAME                LENGTH  CAPACITY  STATE\r\n");
    for (unsigned i = 0; i < BUFFER_COUNT; ++i) {
        struct buffer_info b;
        if (!buffer_describe(i, &b)) continue;
        for (unsigned j = 0; j < NAME_LIMIT; ++j)
            character(b.name[j] ? b.name[j] : ' ');
        column(b.length);
        column(b.capacity);
        text("  ");
        if (b.state == EMPTY) text("EMPTY");
        else if (b.state == IN_USE) text("IN USE");
        else if (b.state == COMPLETE) text("COMPLETE");
        else text("INCOMPLETE");
        text("\r\n");
    }
    pool_status();
}

static void peek_buffer(const char *name, const char *address) {
    buffer_id id = buffer_find(name);
    uintptr_t offset;
    uint8_t byte;
    if (!id) text("No such buffer\r\n");
    else if (!parse_hex(address, &offset)) text("Expected hexadecimal offset\r\n");
    else if (!buffer_read(id, offset, &byte)) text("Outside buffer length\r\n");
    else {
        text(name); text(" +"); number(offset, 16); text("  "); bytes(&byte, 1);
    }
}

enum { EXAM_COLUMNS = 16, EXAM_ROWS = 4 };

static void exam_row(uintptr_t start, const uint8_t *row, unsigned used) {
    // Pad to eight hex digits on Q35. Leave an extra space at the
    // midpoint so the eye can find offsets 8 through F on every row.
    // Four bits per digit. Leave the units digit to number(), even for 0.
    for (unsigned shift = 28; shift && !(start >> shift); shift -= 4) character('0');
    number(start, 16);
    for (unsigned i = 0; i < EXAM_COLUMNS; ++i) {
        if (i == 0 || i == 8) character(' ');
        character(' ');
        if (i < used) hex_byte(row[i]);
        else text("  ");
    }
    // Never let a byte in RAM move the cursor or control the terminal.
    // A real zero displays as 00 and a dot. Missing bytes stay blank.
    text("  |");
    for (unsigned i = 0; i < EXAM_COLUMNS; ++i) {
        if (i >= used) character(' ');
        else character(row[i] >= 32 && row[i] <= 126 ? row[i] : '.');
    }
    text("|\r\n");
}

static void examine(const char *name, const char *address) {
    buffer_id id = name ? buffer_find(name) : 0;
    if (name && !id) { text("No such buffer\r\n"); return; }
    uintptr_t start;
    if (!parse_hex(address, &start)) {
        text(name ? "Expected hexadecimal offset\r\n" : "Expected hexadecimal address\r\n");
        return;
    }
    uintptr_t offset = start;
    if (!name && !scratch_offset(start, &offset)) return;

    // Fetch each byte once for both columns. Named pages need not be
    // adjacent in RAM. buffer_read follows the page list and stops at
    // the produced length, including the readable prefix after BREAK.
    for (unsigned line = 0; line < EXAM_ROWS; ++line) {
        uint8_t row[EXAM_COLUMNS];
        unsigned used = 0;
        while (used < EXAM_COLUMNS) {
            if (name) {
                if (!buffer_read(id, offset, &row[used])) break;
            } else {
                if (offset >= sizeof scratch) break;
                row[used] = scratch[offset];
            }
            // Advance only after a bounded read. An invalid offset near
            // UINTPTR_MAX cannot wrap around to the start of the buffer.
            ++offset;
            ++used;
        }
        if (used) exam_row(start, row, used);
        else if (!line) text("Outside buffer length\r\n");
        if (used < EXAM_COLUMNS) break;
        start += EXAM_COLUMNS;
    }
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

static void transfer(struct line *editor, const char *op, const char *name, bool frames) {
    if (editor != &lines[COM1]) {
        text(op);
        text(" requires binary COM1\r\n");
        return;
    }
    buffer_id id = buffer_find(name);
    bool load = equal(op, "LOAD"), diagnostic = equal(op, "DUMP");
    size_t length = 0;
    // Check state before sending a READY line or reserving the editors.
    // Every export uses the exact produced length, never the page charge.
    const char *error = load ? buffer_begin(id, 0) : buffer_export(id, diagnostic, &length);
    if (error) {
        buffer_result(error);
        return;
    }

    // Cancel the local draft so lost keystrokes cannot splice a command.
    lines[KEYBOARD].used = 0;
    lines[KEYBOARD].cr = lines[KEYBOARD].invalid = false;
    preview();
    bool ok = load ? receive_upload(id, editor->cr, frames)
                   : send_export(id, length, diagnostic, editor->cr, frames);
    editor->cr = false;

    // These summaries belong only on screen. DUMP never turns a failed
    // result into a complete artifact, even when the host acknowledged it.
    const char *result;
    if (load) result = ok ? "COMPLETE\r\n" : "INCOMPLETE\r\n";
    else if (!ok) result = "EXPORT FAILED\r\n";
    else result = diagnostic ? "DUMPED INCOMPLETE\r\n" : "SAVED\r\n";
    while (*result) terminal_put(&display, *result++, false);
}

static void result(struct process_result event) {
    if (event.outcome == REFUSED) {
        text("Launch refused\r\n");
        return;
    }
    const struct x64_diagnostics view = x64_decode(&event.diagnostic);
    if (event.ticks == 4 && view.vector == 6) {
        text("Timer 4 preemptions  progress "); number(view.rax, 10);
        text("  stack intact\r\n");
    }
    text("User CS "); number(view.cs, 16);
    if (event.outcome == EXITED) {
        text("  exit "); number(event.status, 10);
    } else {
        text("  fault "); number(view.vector, 10);
        text("  error "); number(view.error, 16);
        if (event.has_fault_address) {
            text("  address "); number(event.fault_address, 16);
        }
    }
    text("\r\n");
}

static buffer_id borrowed;
static struct program_streams streams;

static void finish_writer(buffer_id id, enum outcome outcome, bool success, const char *message) {
    if (!id) return;
    if (outcome == REFUSED) {
        // No instruction ran. Return even the second reservation to EMPTY.
        if (!buffer_cancel_begin(id)) stop("program output rollback");
        return;
    }
    if (!buffer_finish(id, outcome == EXITED && success)) text(message);
}

static void release_program(struct process_result event) {
    // Once Process retires the grants, a failed tool can still leave a
    // good log. Losing that log cannot undo an otherwise good artifact.
    finish_writer(streams.output, event.outcome, !event.status && !event.output_failed,
                  "Output incomplete\r\n");
    finish_writer(streams.diagnostics, event.outcome, !event.diagnostics_failed,
                  "Diagnostics incomplete\r\n");
    if (streams.input && !buffer_pin(streams.input, false)) stop("program input lifetime");
    streams = (struct program_streams){};
    if (!buffer_pin(borrowed, false)) stop("program buffer lifetime");
    borrowed = 0;
}

// Positional roles cannot repeat. A dash leaves a role unbound. Keep
// unknown names distinct from omissions until every lookup succeeds.
static const char *reserve_streams(const char *input, const char *output, const char *diagnostics) {
    buffer_id source = input ? buffer_find(input) : 0;
    buffer_id target = output ? buffer_find(output) : 0;
    buffer_id log = diagnostics ? buffer_find(diagnostics) : 0;
    if ((input && !source) || (output && !target) || (diagnostics && !log)) return "No such buffer";
    // The image is already pinned. Pinning it again as input fails, and
    // neither pinned buffer can pass the writers' EMPTY check.
    if (source && !buffer_pin(source, true)) return "Input requires a complete buffer";
    const char *error = NULL;
    if (target && log) error = buffer_begin_pair(target, log);
    else if (target || log) error = buffer_begin(target ? target : log, 0);
    if (error) {
        if (source && !buffer_pin(source, false)) stop("program input rollback");
        return error;
    }
    streams = (struct program_streams){source, target, log};
    return NULL;
}

static void run(const struct machine *state, const char *name, const char *input,
                const char *output, const char *diagnostics) {
    struct program_image image = {0};
    struct process_result saved;
    if (name) {
        // Check occupancy before parsing. A refused RUN cannot alter the
        // code page or frame retained by an interrupted Process.
        if (process_snapshot(state, &saved)) { text("RUN refused Process suspended\r\n"); return; }
        buffer_id id = buffer_find(name);
        const char *error = program_load(id, &image);
        if (error || !buffer_pin(id, true)) {
            text("RUN refused "); text(error ? error : "Buffer unavailable"); text("\r\n");
            return;
        }
        error = reserve_streams(input, output, diagnostics);
        if (error) {
            if (!buffer_pin(id, false)) stop("program pin rollback");
            text("RUN refused "); text(error); text("\r\n");
            return;
        }
        borrowed = id;
    } else {
        if (!process_snapshot(state, &saved)) { text("No suspended process\r\n"); return; }
        if (!borrowed || !buffer_capacity(borrowed) || !saved.resumable) {
            text("CONT refused Unsafe context\r\n");
            return;
        }
    }
    text("Running\r\n");
    terminal_present(&display, "", 0);
    struct process_result event = name
        ? process_run(state, image.code, image.length, image.entry, streams)
        : process_continue(state);
    if (event.outcome == SUSPENDED) {
        // BREAK is global, even when a local command initiated the run.
        for (unsigned i = 0; i < 2; ++i) {
            lines[i].used = 0;
            lines[i].invalid = lines[i].cr = false;
        }
        text(event.resumable ? "BREAK  suspended\r\n" : "Unsafe context  suspended\r\n");
        return;
    }
    release_program(event);
    result(event);
}

static void storage(const struct machine *state, const struct handoff *boot,
                    enum nvme_operation mode, uint64_t lba) {
    struct process_result event = process_driver(state, mode, lba);
    if (event.outcome == REFUSED) { text("Launch refused\r\n"); return; }
    const struct x64_diagnostics view = x64_decode(&event.diagnostic);
    if (event.has_fault_address) {
        text("Driver fault "); number(event.fault_address, 16);
        text("  CS "); number(view.cs, 16); text("  controller stopped\r\n");
        return;
    }
    if (mode == NVME_READ_BLOCK && event.outcome == EXITED && event.status == 2) {
        text("READ out of range\r\n");
        return;
    }
    // Process makes data visible only after successful driver retirement.
    // The monitor still decides whether this is the intended boot disk.
    const struct nvme_report *r = event.data;
    if (!r) {
        text("Driver failed  vector "); number(view.vector, 10);
        // An interrupted or faulted driver never supplied an exit status.
        if (event.outcome == EXITED) { text("  code "); number(event.status, 10); }
        text("\r\n");
        return;
    }
    if (mode == NVME_READ_BLOCK) {
        if (!boot_match(boot, r, state->dma.serial, lba)) {
            text("READ refused Boot identity mismatch\r\n");
            return;
        }
        text("READ "); number(lba, 10); text(" OK 512 bytes\r\n");
        for (unsigned i = 0; i < sizeof r->data; i += 32) bytes(r->data + i, 32);
        return;
    }
    text("NVMe ");
    for (unsigned i = 0; i < sizeof r->serial && r->serial[i] != ' '; ++i)
        character(r->serial[i]);
    text(" NS "); number(r->nsid, 10);
    text(" blocks "); number(r->blocks, 10);
    text(" bytes "); number(r->block_bytes, 10);
    text("  CS "); number(view.cs, 16); text("\r\n");
}

static void command(struct line *editor, const struct handoff *boot, const struct machine *state) {
    char *line = editor->data;
    // Split the private line in place. Only RUN accepts stream arguments.
    // Reject extra input before dispatch so a malformed write has no effect.
    char *word[5];
    unsigned count = 0;
    while (*line) {
        if (*line == ' ') { ++line; continue; }
        // PUT consumes the whole remaining value. Preserve spaces so
        // the byte parser can distinguish "48 31" from "4 831".
        if (count == 2 && equal(word[0], "PUT")) {
            buffer_result(put_hex(buffer_find(word[1]), line));
            return;
        }
        // Even surplus arguments commit a recognized GO. Never route
        // this command through a recoverable syntax error or RUN.
        if (count == 2 && equal(word[0], "GO")) stop("GO entry");
        if (count == 5 || (count == 3 && !equal(word[0], "RUN"))) {
            text("Too many arguments\r\n");
            return;
        }
        word[count++] = line;
        while (*line && *line != ' ') ++line;
        if (*line) *line++ = 0;
    }
    if (!count) return;
    const char *op = word[0];
    if (equal(op, "GO")) {
        uintptr_t entry;
        if (count != 2 || !parse_hex(word[1], &entry)) stop("GO entry");
        // A suspended process has already lost its CPU and device views.
        // Discard the parked frame without scheduling it again.
        process_abort();
        raw_handoff(state, (uintptr_t)scratch, entry);
    }
    if (count == 1 && equal(op, "HELP")) {
        text("HELP  TEST FAIL  TEST USER  TEST FAULT  TEST TIMER  STATUS  REGS  MAP\r\n"
             "PEEK address  POKE address byte  (hex, physical scratch in STATUS)\r\n"
             "EXAM address  EXAM name offset  (hex, up to 64 bytes)  PLACE name [address]\r\n"
             "GO address  (hex, scratch, privileged, no return or BREAK)\r\n"
             "CREATE name size  BUFFERS  DROP name  (decimal bytes, K or M)\r\n"
             "PUT name 48 31 C0  (or 4831C0, - for zero bytes)  PEEK name offset\r\n"
             "TEST NVME  TEST DRIVERFAULT  READ block  (decimal, 512 bytes)\r\n"
             "RUN name [input [output [log]]]  (- omits a stream)  REGS  CONT  ABORT  BREAK suspends\r\n"
             "LOAD / SAVE / DUMP name [FRAMES]  (binary COM1)\r\n");
    } else if (count == 2 && equal(op, "TEST") && equal(word[1], "FAIL")) test_failure();
    else if (count == 2 && equal(op, "TEST") && equal(word[1], "USER"))
        result(process_test(state, SIMPLE, (uintptr_t)scratch));
    else if (count == 2 && equal(op, "TEST") && equal(word[1], "FAULT"))
        result(process_test(state, DENIED, (uintptr_t)scratch));
    else if (count == 2 && equal(op, "TEST") && equal(word[1], "TIMER"))
        result(process_test(state, SPINNER, (uintptr_t)scratch));
    else if (count == 2 && equal(op, "TEST") && equal(word[1], "NVME")) storage(state, boot, NVME_IDENTIFY, 0);
    else if (count == 2 && equal(op, "TEST") && equal(word[1], "DRIVERFAULT")) storage(state, boot, NVME_FAULT_PROBE, 0);
    else if (count == 2 && equal(op, "READ")) {
        uint64_t lba = 0;
        for (const char *p = word[1]; *p; ++p) {
            unsigned d = (unsigned)(*p - '0');
            if (d > 9 || lba > (UINT64_MAX - d) / 10) {
                text("Expected decimal block\r\n");
                return;
            }
            lba = lba * 10 + d;
        }
        storage(state, boot, NVME_READ_BLOCK, lba);
    }
    else if (count == 1 && equal(op, "STATUS")) report(boot, state);
    else if (count == 1 && equal(op, "REGS")) registers(state);
    else if (count == 1 && equal(op, "MAP")) memory_map(boot);
    else if (count == 3 && equal(op, "CREATE")) buffer_result(buffer_create(word[1], word[2]));
    else if (count == 1 && equal(op, "BUFFERS")) inventory();
    else if (count == 2 && equal(op, "DROP")) buffer_result(buffer_drop(buffer_find(word[1])));
    else if ((count == 2 || (count == 3 && equal(word[2], "FRAMES"))) &&
             (equal(op, "LOAD") || equal(op, "SAVE") || equal(op, "DUMP")))
        transfer(editor, op, word[1], count == 3);
    else if ((count == 2 || count == 3) && equal(op, "PLACE"))
        place(word[1], count == 3 ? word[2] : NULL);
    else if (count == 2 && equal(op, "EXAM")) examine(NULL, word[1]);
    else if (count == 3 && equal(op, "EXAM")) examine(word[1], word[2]);
    else if (count == 3 && equal(op, "PEEK")) peek_buffer(word[1], word[2]);
    else if (count == 2 && equal(op, "PEEK")) memory(word[1], NULL);
    else if (count == 3 && equal(op, "POKE")) memory(word[1], word[2]);
    else if (count >= 2 && equal(op, "RUN")) {
        for (unsigned i = 2; i < 5; ++i)
            if (i >= count || equal(word[i], "-")) word[i] = NULL;
        run(state, word[1], word[2], word[3], word[4]);
    } else if (count == 1 && equal(op, "CONT")) run(state, NULL, NULL, NULL, NULL);
    else if (count == 1 && equal(op, "ABORT")) {
        if (!process_abort()) { text("No suspended process\r\n"); return; }
        release_program((struct process_result){.outcome = FAULTED});
        text("Aborted\r\n");
    }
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
    command(line, boot, state);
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
