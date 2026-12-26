// microkernel/process.c  |  Give one unprivileged program a private lifetime.
//
// The image owns the pages before and after the launch. There is no
// allocator, shared heap or implicit device access. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "process.h"
#include "../hal/user.h"
#include "../monitor/buffers.h"

static uintptr_t fault_address;
static unsigned process_ticks;
static bool stopped;
alignas(PAGE) static uint8_t stack[PAGE];
// The driver report is consumed immediately after a successful return.
// A new Process launch clears it before any new data can be published.
alignas(PAGE) static union {
    struct nvme_report value;
    uint8_t bytes[PAGE];
} report;
static_assert(sizeof report == PAGE);
// A5 places a 16-byte entry for each live grant after its 48-byte
// header. Keep the rest of this user-readable page free of kernel data.
struct stream_grant {
    uint32_t role, handle, rights, flags;
};
static_assert(sizeof(struct stream_grant) == 16);
struct launch {
    uint32_t magic;
    uint16_t version, header;
    uint32_t length, flags;
    uint64_t minimum, maximum;
    uint32_t grants, arguments;
    uint64_t reserved;
    struct stream_grant stream[3];
    uint8_t padding[PAGE - 48 - 3 * sizeof(struct stream_grant)];
};
static_assert(offsetof(struct launch, stream) == 48);
// The kernel fills this page before launch. HAL maps it read-only to
// ring 3. Reuse the same page across BREAK and CONT, including its length.
alignas(PAGE) static struct launch record =
    {0x504c444d, 1, 48, 48, 0, 3 * PAGE, 3 * PAGE, 0, 0, 0, {}, {}};
// Both driver modes own the private report page. Identify adds three
// DMA pages. Only READ adds a submission and completion queue for I/O.
alignas(PAGE) static const struct launch admin_record =
    {0x504c444d, 1, 48, 48, 0, 7 * PAGE, 7 * PAGE, 0, 0, 0, {}, {}};
alignas(PAGE) static const struct launch read_record =
    {0x504c444d, 1, 48, 48, 0, 9 * PAGE, 9 * PAGE, 0, 0, 0, {}, {}};
static_assert(sizeof record == PAGE);

static void clear(void *p, size_t size) {
    volatile uint8_t *bytes = p;
    while (size--) *bytes++ = 0;
}

// Only these private bindings identify the reservations. The program
// selects a handle on every call and cannot redirect it by naming a role.
struct writer {
    buffer_id id;
    bool failed;
};
static struct writer output, diagnostics;
static buffer_id input;
static size_t cursor;
enum { WRITE_BYTE = 1, RAW_WRITE = 2, RAW_READ = 3 };
enum { STREAM_OK, STREAM_INVALID, STREAM_FULL, STREAM_END };
enum { INPUT_HANDLE = 10, OUTPUT_HANDLE = 11, DIAGNOSTIC_HANDLE = 12 };
enum { READABLE_VIEW = 0x00010100, WRITABLE_VIEW = 0x00080100 };

static void bind_streams(struct program_streams streams) {
    input = streams.input;
    cursor = 0;
    if (input)
        record.stream[record.grants++] = (struct stream_grant){1, INPUT_HANDLE, 1, READABLE_VIEW};
    output = (struct writer){.id = streams.output};
    diagnostics = (struct writer){.id = streams.diagnostics};
    if (streams.output)
        record.stream[record.grants++] = (struct stream_grant){2, OUTPUT_HANDLE, 2, WRITABLE_VIEW};
    if (streams.diagnostics)
        record.stream[record.grants++] = (struct stream_grant){3, DIAGNOSTIC_HANDLE, 2, WRITABLE_VIEW};
    record.length = record.header + record.grants * sizeof(struct stream_grant);
    user_cpu.rdx = record.length;
}

// One counted call fits in registers. Compare full-width arguments
// before narrowing. Commit only the confirmed prefix, low byte first.
static unsigned write_stream(uint64_t operation, uint64_t handle, uint64_t bytes,
                             uint64_t count, uint64_t *done) {
    struct writer *writer;
    if (handle == OUTPUT_HANDLE) writer = &output;
    else if (handle == DIAGNOSTIC_HANDLE) writer = &diagnostics;
    else {
        // Preserve the original single-byte call's bad-handle rule.
        // An absent counted role has no destination to mark incomplete.
        if (operation == WRITE_BYTE && output.id) output.failed = true;
        return STREAM_INVALID;
    }
    if (!writer->id) return STREAM_INVALID;
    if (count > 8 || (operation == WRITE_BYTE && bytes > 255)) {
        writer->failed = true;
        return STREAM_INVALID;
    }
    while (*done < count) {
        if (!buffer_append(writer->id, (uint8_t)bytes)) {
            writer->failed = true;
            return STREAM_FULL;
        }
        ++*done;
        bytes >>= 8;
    }
    return STREAM_OK;
}

static unsigned read_stream(uint64_t handle, uint64_t count, uint64_t *bytes, uint64_t *done) {
    *bytes = 0;
    if (!input || handle != INPUT_HANDLE || count > 8) return STREAM_INVALID;
    // The Monitor pins this immutable reservation for our entire lifetime.
    // A short final read returns progress. Only the next positive request
    // sees EOF. A zero request never tests or advances the cursor.
    while (*done < count) {
        uint8_t byte;
        if (!buffer_read(input, cursor, &byte)) return *done ? STREAM_OK : STREAM_END;
        *bytes |= (uint64_t)byte << (8 * *done);
        ++cursor;
        ++*done;
    }
    return STREAM_OK;
}

static void stream_call(void) {
    uint64_t operation = user_cpu.rax, done = 0;
    if (operation == RAW_READ) {
        user_cpu.rax = read_stream(user_cpu.rcx, user_cpu.r8, &user_cpu.rdx, &done);
        user_cpu.r8 = done;
    } else if (operation == WRITE_BYTE || operation == RAW_WRITE) {
        bool single = operation == WRITE_BYTE;
        unsigned status = write_stream(operation, user_cpu.rcx, user_cpu.rdx,
                                       single ? 1 : user_cpu.r8, &done);
        // The original byte call preserves R8 and returns only 0 or 1.
        user_cpu.rax = single ? status != STREAM_OK : status;
        if (!single) user_cpu.r8 = done;
    } else {
        user_cpu.rax = STREAM_INVALID;
        user_cpu.r8 = 0;
    }
}

static bool progressed(uint64_t last) {
    // The loop never yields. Each preemption must find a larger counter
    // and the original marker both in RBX and on the private user stack.
    uint64_t marker;
    __builtin_memcpy(&marker, stack + PAGE - 8, 8);
    uint64_t ip = user_cpu.rip - USER_TEXT;
    return (ip == 6 || ip == 9 || ip == 14) && user_cpu.rsp == USER_TOP - 8
        && user_cpu.rbx == 0x12345678 && marker == user_cpu.rbx && user_cpu.rax > last;
}

static void prepare(unsigned entry) {
    clear(&user_cpu, sizeof user_cpu);
    clear(&report, sizeof report);
    fault_address = 0;
    user_cpu.cs = USER_CS;
    user_cpu.ss = USER_SS;
    user_cpu.rip = USER_TEXT + entry;
    user_cpu.rsp = USER_TOP;
    user_cpu.flags = 0x202; // Fixed bit 1, IF on and no I/O privilege.
    user_cpu.rcx = USER_RECORD;
    user_cpu.rdx = 48;
    process_ticks = 0;
}

static bool user_selector(uint16_t selector) {
    // These are the only GDT slots a user can load into DS/ES/FS/GS.
    // The low two bits are the requested privilege level. Never allow
    // an LDT selector or a system descriptor into the kernel restore.
    unsigned slot = selector & ~3u;
    return !slot || slot == (USER_SS & ~3u) || slot == (USER_CS & ~3u);
}

static bool safe_frame(void) {
    // A user can move RSP anywhere. Do not feed an untrusted stack or
    // control frame to IRETQ in ring zero. Require IF, forbid NT and IOPL.
    return user_cpu.cs == USER_CS && user_cpu.ss == USER_SS
        && user_selector(user_cpu.ds) && user_selector(user_cpu.es)
        && user_selector(user_cpu.fs) && user_selector(user_cpu.gs)
        && user_cpu.rip >= USER_TEXT && user_cpu.rip < USER_TEXT + PAGE
        && user_cpu.rsp >= USER_STACK && user_cpu.rsp <= USER_TOP
        && (user_cpu.flags & 0x7200) == 0x200;
}

static struct process_result observation(const struct machine *state, enum outcome outcome) {
    // Copy after the HAL has returned to its kernel map. No caller can
    // mutate the parked IRETQ frame through this value.
    return (struct process_result){
        .outcome = outcome,
        .cs = user_cpu.cs, .rip = user_cpu.rip, .rsp = user_cpu.rsp,
        .rax = user_cpu.rax, .rbx = user_cpu.rbx, .rcx = user_cpu.rcx,
        .rdx = user_cpu.rdx, .flags = user_cpu.flags,
        .vector = user_cpu.vector, .error = user_cpu.error,
        .fault_address = user_cpu.vector == 14 ? fault_address : 0,
        .ticks = process_ticks,
        .output_failed = output.failed, .diagnostics_failed = diagnostics.failed,
        .resumable = stopped && user_ready(state) && safe_frame()
    };
}

bool process_snapshot(const struct machine *state, struct process_result *out) {
    if (!stopped) return false;
    *out = observation(state, SUSPENDED);
    return true;
}

static void reclaim(void) {
    // A returned result already contains its own register values. Erase
    // the retained control frame before this slot can be reused.
    stopped = false;
    input = 0;
    cursor = 0;
    output = diagnostics = (struct writer){};
    // Even a bare RUN can read all 4096 mapped bytes, including padding.
    clear(record.stream, sizeof record.stream);
    record.grants = 0;
    record.length = record.header;
    clear(user_code, PAGE);
    clear(stack, PAGE);
    clear(&user_cpu, sizeof user_cpu);
    fault_address = 0;
    process_ticks = 0;
}

bool process_abort(void) {
    if (!stopped) return false;
    reclaim();
    clear(&report, sizeof report);
    return true;
}

// Only uploaded RUN owns a buffer pin and can be suspended for CONT.
// Built-in tests are bounded and return a terminal result to the prompt.
enum run_kind { UPLOADED, BUILTIN, TIMER_TEST };
static struct process_result execute(const struct machine *state, enum run_kind kind) {
    user_map(state, &record, (uintptr_t)stack);
    uint64_t last = 0;
    for (;;) {
        user_slice();
        if (kind == UPLOADED && user_cpu.vector == USER_STREAM) {
            // INT 81h saves the next instruction. Commit the transfer
            // and its return registers before honoring a pending BREAK.
            stream_call();
            // Each entry restarts the one-shot timer. Poll BREAK here
            // too, or a tight loop of calls could postpone it forever.
        } else if (user_cpu.vector != USER_TIMER) break;
        if (kind != TIMER_TEST) {
            if (kind == BUILTIN) {
                if (!safe_frame()) break;
                continue;
            }
            // Read the UART cause before returning to the prompt, even
            // when the saved frame is unsafe. Leaving BREAK pending would
            // make the monitor print a second, misleading prompt.
            bool requested = process_break();
            if (!requested && safe_frame()) continue;
            user_unmap();
            stopped = true;
            return observation(state, SUSPENDED);
        }
        if (!safe_frame() || !progressed(last) || ++process_ticks > 4) break;
        last = user_cpu.rax;
        // Ask the loop to take its fault path after the fourth resume.
        // Do not edit any saved register, flags or instruction pointer.
        if (process_ticks == 4) stack[PAGE - 24] = 1;
    }
    if (user_cpu.vector == 14)
        __asm__ volatile("mov %%cr2, %0" : "=r"(fault_address));
    user_unmap();
    struct process_result result = observation(state, user_cpu.vector == USER_EXIT ? EXITED : FAULTED);
    reclaim();
    return result;
}

struct process_result process_run(const struct machine *state, const uint8_t *code,
                                  size_t length, unsigned entry, struct program_streams streams) {
    if (stopped || !user_ready(state) || !code || !length || length > PAGE || entry >= length
        || (streams.input && (streams.input == streams.output || streams.input == streams.diagnostics))
        || (streams.diagnostics && streams.output == streams.diagnostics))
        return (struct process_result){.outcome = REFUSED};
    // Only a validated image reaches this point. The Monitor's staging
    // page remains its own, while Process owns the executable copy.
    clear(user_code, PAGE);
    volatile uint8_t *page = user_code;
    for (size_t i = 0; i < length; ++i) page[i] = code[i];
    prepare(entry);
    bind_streams(streams);
    return execute(state, UPLOADED);
}

struct process_result process_continue(const struct machine *state) {
    if (!stopped || !user_ready(state) || !safe_frame())
        return (struct process_result){.outcome = REFUSED};
    stopped = false;
    return execute(state, UPLOADED);
}

struct process_result process_test(const struct machine *state, enum fixture test, uintptr_t scratch) {
    if (stopped || !user_ready(state)) return (struct process_result){.outcome = REFUSED};
    prepare(0);
    if (test == SPINNER) {
        // MOV EBX,marker / PUSH RBX / INC RAX / CMP byte [RSP-16],0
        // / JE back to INC / UD2. UD2 deliberately raises exception 6.
        static const uint8_t spin[] = {
            0xbb,0x78,0x56,0x34,0x12, 0x53, 0x48,0xff,0xc0,
            0x80,0x7c,0x24,0xf0,0, 0x74,0xf6, 0x0f,0x0b
        };
        __builtin_memcpy(user_code, spin, sizeof spin);
        return execute(state, TIMER_TEST);
    }
    if (test == DENIED) {
        // MOVABS RAX,scratch, then MOV byte [RAX],A5. This page is
        // writable by the monitor but has no user permission. If the
        // CPU ever allows that store, INT 80h makes the failure visible.
        static const uint8_t attempt[] = {
            0x48, 0xb8, 0,0,0,0,0,0,0,0, 0xc6, 0x00, 0xa5, 0xcd, 0x80
        };
        __builtin_memcpy(user_code, attempt, sizeof attempt);
        __builtin_memcpy(user_code + 2, &scratch, 8);
        return execute(state, BUILTIN);
    }
    // MOV AX,CS followed by INT 80h. The process returns its own code
    // selector through RAX. The CPU records the selector independently.
    static const uint8_t simple[] = {0x66, 0x8c, 0xc8, 0xcd, 0x80};
    __builtin_memcpy(user_code, simple, sizeof simple);
    return execute(state, BUILTIN);
}

// This is a separately linked, built-in driver. Only this exact payload
// can receive the device window. An uploaded image has no such path.
#include "driver_image.h"

static_assert(sizeof driver_code <= PAGE);

struct process_result process_driver(const struct machine *state, enum nvme_operation mode, uint64_t lba) {
    if (stopped || !user_ready(state)) return (struct process_result){.outcome = REFUSED};
    prepare(DRIVER_ENTRY);
    report.value.mode = mode;
    report.value.lba = lba;
    for (unsigned i = 0; i < sizeof driver_code; ++i) user_code[i] = driver_code[i];
    // Enter the C routine with the stack alignment of a normal x64 CALL
    // and space for four argument slots. There is no return to ring zero
    // through this stack. The driver must exit via the interrupt gate.
    user_cpu.rsp -= 40;
    bool io = mode == NVME_READ_BLOCK;
    driver_bind(state, (uintptr_t)&report, io);
    user_map(state, io ? &read_record : &admin_record, (uintptr_t)stack);
    for (;;) {
        user_slice();
        if (user_cpu.vector != USER_TIMER) break;
        // A driver may have DMA in flight. On BREAK or a stalled driver,
        // reclaim the binding instead of offering an unsafe continuation.
        if (process_break() || !safe_frame() || ++process_ticks == 128) break;
    }
    if (user_cpu.vector == 14)
        __asm__ volatile("mov %%cr2, %0" : "=r"(fault_address));
    user_unmap();
    driver_unbind(state);
    struct process_result result = observation(state, user_cpu.vector == USER_EXIT ? EXITED : FAULTED);
    reclaim();
    // HAL retirement above must complete before a caller receives data.
    // A fault, out-of-range read or failed driver exit supplies no data.
    if (result.outcome == EXITED && result.rax == 0 && mode != NVME_FAULT_PROBE)
        result.data = &report.value;
    return result;
}
