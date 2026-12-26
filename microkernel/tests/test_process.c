// microkernel/tests/test_process.c  |  Exercise Process policy on the host.
//
// A scripted CPU supplies events instead of executing the staged bytes.
// Use the guest's Process and monitor buffers. See ../docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../process.h"
#include "../../monitor/buffers.h"

static struct machine { bool ready; } host = {true};
static const uint64_t wide_status = 1ull << 40;
alignas(PAGE) uint8_t user_code[PAGE];
static bool live, mapped, pending, safe = true;
static struct nvme_report *bound;
static bool retired;
static uint8_t *stack;
static struct cpu_event script[8];
static unsigned turns, next;
static bool awaiting_answer;
static uint64_t status, transferred;

static void queue(struct cpu_event event) {
    assert(turns < sizeof script / sizeof *script);
    script[turns++] = event;
}

bool user_ready(const struct machine *state) { return state->ready; }
bool cpu_safe(void) { return safe; }

void cpu_prepare(unsigned entry, uint32_t record_bytes, bool driver) {
    assert(!live && entry == (driver ? 3 : 0) && record_bytes >= 48);
    live = true;
}

void user_map(const struct machine *state, const void *record, uintptr_t address) {
    assert(user_ready(state) && live && !mapped && record && address);
    stack = (uint8_t *)address;
    mapped = true;
}

struct cpu_event cpu_step(void) {
    assert(mapped && !awaiting_answer && next < turns);
    // Leave a trace in private memory so the next launch can detect a leak.
    assert(stack[0] == (next ? 0xa5 : 0));
    stack[0] = 0xa5;
    // Even a failed driver may have written plausible bytes before it stopped.
    if (bound) {
        bound->data[0] = 0x71;
        bound->entries[GPT_MAX_BYTES - 1] = 0xaa;
    }
    awaiting_answer = script[next].reason == CPU_CALL;
    return script[next++];
}

bool process_break(void) {
    assert(!awaiting_answer);
    bool requested = pending;
    pending = false;
    return requested;
}

void user_unmap(void) {
    assert(mapped && !awaiting_answer);
    mapped = false;
}

void cpu_snapshot(struct cpu_diagnostics *copy) {
    assert(live && !mapped);
    *copy = (struct cpu_diagnostics){.bytes = {next}};
}

void cpu_clear(void) {
    assert(!mapped);
    live = false;
}

void cpu_answer(uint64_t result, uint64_t count, uint64_t) {
    assert(awaiting_answer);
    status = result;
    transferred = count;
    awaiting_answer = false;
}

unsigned cpu_stage_driver(void) {
    user_code[3] = 0xd1;
    return 3;
}

uint32_t driver_namespace(const struct machine *state) {
    assert(user_ready(state));
    return 7;
}

void driver_bind(const struct machine *state, uintptr_t report, bool io) {
    assert(user_ready(state) && !bound && !mapped && io);
    bound = (struct nvme_report *)report;
    assert(bound->nsid == 7 && !bound->entries[GPT_MAX_BYTES - 1]);
    assert(bound->mode == NVME_READ_BLOCK && bound->lba == 1 && !bound->data[0]);
}

void driver_unbind(const struct machine *state) {
    assert(user_ready(state) && bound && !mapped);
    bound = NULL;
    retired = true;
}

void cpu_fixture(enum fixture test, uintptr_t) {
    assert(test == SPINNER);
    user_code[0] = 0x5a;
}

bool cpu_timer_progress(const uint8_t *page, uint64_t *last) {
    if (page != stack || next <= *last) return false;
    *last = next;
    return true;
}

void cpu_finish_timer(uint8_t *page) {
    // The synthetic loop reaches its deliberate fault only when released.
    assert(page == stack && next == 4);
    queue((struct cpu_event){.reason = CPU_FAULT});
}

static struct process_result run(struct program_streams streams) {
    const uint8_t image[] = {0x53};
    return process_run(&host, image, sizeof image, 0, streams);
}

static void released(void) {
    static const uint8_t blank[PAGE];
    struct process_result snapshot;
    assert(!live && !mapped && next == turns && !pending && !awaiting_answer);
    assert(!memcmp(stack, blank, PAGE) && !memcmp(user_code, blank, PAGE));
    assert(!process_snapshot(&host, &snapshot) && !process_abort());
    assert(process_continue(&host).outcome == REFUSED);
    next = turns = 0;
}

static void exits_and_faults(void) {
    queue((struct cpu_event){.reason = CPU_EXIT});
    struct process_result result = run((struct program_streams){});
    assert(result.outcome == EXITED && result.status == 0);
    assert(!result.output_failed && !result.diagnostics_failed);
    released();

    queue((struct cpu_event){.reason = CPU_PREEMPT});
    queue((struct cpu_event){.reason = CPU_EXIT, .status = wide_status});
    result = run((struct program_streams){});
    assert(result.outcome == EXITED && result.status == wide_status && !result.has_fault_address);
    released();

    queue((struct cpu_event){.reason = CPU_FAULT, .has_fault_address = true, .fault_address = 37});
    result = run((struct program_streams){});
    assert(result.outcome == FAULTED && result.has_fault_address && result.fault_address == 37);
    assert(!result.status && !result.data && !result.resumable);
    released();

    queue((struct cpu_event){.reason = CPU_FAULT, .has_fault_address = true});
    result = run((struct program_streams){});
    assert(result.outcome == FAULTED && result.has_fault_address && !result.fault_address);
    released();

    queue((struct cpu_event){.reason = CPU_FAULT});
    result = run((struct program_streams){});
    assert(result.outcome == FAULTED && !result.has_fault_address && !result.fault_address);
    released();
}

static void timer_probe(void) {
    for (unsigned i = 0; i < 4; ++i) queue((struct cpu_event){.reason = CPU_PREEMPT});
    struct process_result result = process_test(&host, SPINNER, 0);
    assert(result.outcome == FAULTED && result.ticks == 4 && next == 5);
    released();
}

static void unsafe_stop(void) {
    safe = false;
    queue((struct cpu_event){.reason = CPU_PREEMPT});
    struct process_result result = run((struct program_streams){});
    assert(result.outcome == SUSPENDED && !result.resumable && !mapped && live);
    assert(result.diagnostic.bytes[0] == 1);
    result.diagnostic.bytes[0] = 0;
    assert(process_continue(&host).outcome == REFUSED);
    assert(run((struct program_streams){}).outcome == REFUSED);
    assert(process_driver(&host, NVME_READ_BLOCK, 1).outcome == REFUSED);
    assert(process_test(&host, SIMPLE, 0).outcome == REFUSED);
    assert(process_snapshot(&host, &result) && result.outcome == SUSPENDED);
    assert(!result.resumable && result.diagnostic.bytes[0] == 1);
    assert(process_abort());
    released();
    safe = true;
}

static void interrupted_write(bool short_output) {
    // Stage 0 grants handles 11 and 12 for output and diagnostics.
    // Reverse the capacities to make each writer fail in isolation.
    assert(!buffer_create("OUT", short_output ? "1" : "4"));
    assert(!buffer_create("LOG", short_output ? "4" : "1"));
    buffer_id out = buffer_find("OUT"), log = buffer_find("LOG");
    assert(!buffer_begin_pair(out, log));
    queue((struct cpu_event){.reason = CPU_CALL, .call = {RAW_WRITE, 11, 0x4241, 2}});
    queue((struct cpu_event){.reason = CPU_CALL, .call = {RAW_WRITE, 12, 0x4443, 2}});
    queue((struct cpu_event){.reason = CPU_EXIT});
    pending = true;
    struct process_result result = run((struct program_streams){.output = out, .diagnostics = log});
    assert(result.outcome == SUSPENDED && result.resumable && next == 1 && !pending);
    assert(status == (short_output ? 2 : 0) && transferred == (short_output ? 1 : 2));
    assert(result.output_failed == short_output && !result.diagnostics_failed);
    uint8_t byte;
    assert(buffer_read(out, 0, &byte) && byte == 'A' && !buffer_read(log, 0, &byte));

    // CONT must recheck readiness. Refusal leaves the answered call parked.
    host.ready = false;
    assert(process_continue(&host).outcome == REFUSED);
    assert(process_snapshot(&host, &result) && !result.resumable && next == 1);
    host.ready = true;
    result = process_continue(&host);
    assert(result.outcome == EXITED && result.status == 0);
    assert(status == (short_output ? 0 : 2) && transferred == (short_output ? 2 : 1));
    assert(result.output_failed == short_output && result.diagnostics_failed == !short_output);
    assert(buffer_read(log, 0, &byte) && byte == 'C');
    assert(buffer_read(short_output ? log : out, 1, &byte) && byte == (short_output ? 'D' : 'B'));
    assert(!buffer_read(out, 2, &byte) && !buffer_read(log, 2, &byte));
    assert(buffer_finish(out, true) == !short_output);
    assert(buffer_finish(log, true) == short_output);
    assert(!buffer_drop(out) && !buffer_drop(log));
    released();
}

static void driver_return(struct cpu_event event, enum outcome expected) {
    retired = false;
    queue(event);
    struct process_result result = process_driver(&host, NVME_READ_BLOCK, 1);
    assert(retired && !bound && result.outcome == expected && !result.resumable);
    assert(result.status == event.status);
    if (expected == EXITED && !event.status)
        assert(result.data && result.data->data[0] == 0x71);
    else
        assert(!result.data);
    released();
}

int main(void) {
    timer_probe();
    unsafe_stop();
    interrupted_write(true);
    interrupted_write(false);
    exits_and_faults();
    driver_return((struct cpu_event){.reason = CPU_EXIT}, EXITED);
    driver_return((struct cpu_event){.reason = CPU_EXIT, .status = wide_status}, EXITED);
    driver_return((struct cpu_event){.reason = CPU_FAULT}, FAULTED);
    pending = true;
    driver_return((struct cpu_event){.reason = CPU_PREEMPT}, FAULTED);
    puts("Process host tests passed");
}
