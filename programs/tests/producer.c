// programs/tests/producer.c  |  Observe separate counted transfers from ring 3.
//
// Return success even after a correctly reported short write. This makes
// the launcher prove it remembers the loss itself. See ../docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "../streams.h"

static bool produce(uint32_t handle, uint64_t bytes, unsigned expected, bool empty) {
    struct transfer zero = raw(RAW_WRITE, handle, bytes, 0);
    if (zero.count || zero.status != (handle ? OK : INVALID)) return false;
    if (empty) return true;
    struct transfer write = raw(RAW_WRITE, handle, bytes, 3);
    if (!handle) return !expected && write.status == INVALID && !write.count;
    return write.count == expected && write.status == (expected < 3 ? FULL : OK);
}

uint64_t program_main(const struct launch *record, size_t length) {
    struct streams s;
    if (!discover(record, length, &s)) return 10;
    // A three-byte input can specify the exit choice and the counts
    // expected on this run. Without it, expect each present writer to fit.
    uint8_t mode = '0', output = s.output ? 3 : 0, log = s.diagnostics ? 3 : 0;
    if (s.input) {
        struct transfer plan = raw(RAW_READ, s.input, 0, 3);
        if (plan.status || plan.count != 3) return 13;
        mode = plan.bytes;
        output = plan.bytes >> 8;
        log = plan.bytes >> 16;
    }
    if (!produce(s.output, 0xff8000, output, mode == 'E')) return 11;
    if (!produce(s.diagnostics, 0x6e7552, log, mode == 'E')) return 12; // "Run"
    if (mode == 'F') __builtin_trap(); // UD2 after both writes, no orderly exit.
    return mode == '7' ? 7 : 0;
}
