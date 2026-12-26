// programs/tests/probe.c  |  Check the raw trap at a stream's boundaries.
//
// The host supplies either no input, a complete empty stream or all 256
// octets in order. See ../docs/README.md for the register contract.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "../streams.h"

static bool denied(uint64_t operation, uint32_t handle, uint64_t count) {
    struct transfer t = raw(operation, handle, 0xff, count);
    return t.status == INVALID && !t.count;
}

uint64_t program_main(const struct launch *record, size_t length) {
    struct streams s;
    if (!discover(record, length, &s)) return 1;
    // A bare relaunch must not retain the previous Process's handles.
    // These are the candidate values independently observed by QMP.
    if (!record->grants && (!denied(RAW_READ, 10, 1) ||
        !denied(RAW_WRITE, 11, 1) || !denied(RAW_WRITE, 12, 1))) return 10;
    for (unsigned i = 0; i <= 1; ++i) {
        if (!denied(RAW_WRITE, s.input, i) || !denied(RAW_READ, s.output, i) ||
            !denied(RAW_READ, s.diagnostics, i)) return 2;
        if (!s.input && !denied(RAW_READ, s.input, i)) return 3;
    }
    if (!s.input) return 0;
    if (!denied(RAW_READ, s.input, 9)) return 4;
    struct transfer zero = raw(RAW_READ, s.input, 0, 0);
    if (zero.status || zero.count) return 5;
    unsigned total = 0;
    // Seven at a time forces a four-byte final transfer for 256 octets.
    for (;;) {
        struct transfer t = raw(RAW_READ, s.input, 0, 7);
        if (t.status == END && !t.count) break;
        if (t.status || total >= 256 || t.count != (total == 252 ? 4u : 7u)) return 6;
        for (unsigned i = 0; i < t.count; ++i) {
            if ((uint8_t)t.bytes != total++) return 7;
            t.bytes >>= 8;
        }
        if (t.bytes) return 8;
    }
    zero = raw(RAW_READ, s.input, 0, 0);
    struct transfer eof = raw(RAW_READ, s.input, 0, 1);
    if (zero.status || zero.count || eof.status != END || eof.count) return 9;
    return total;
}
