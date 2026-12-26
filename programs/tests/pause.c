// programs/tests/pause.c  |  Give QMP time to interrupt real stream calls.
//
// The host recognizes lower-case output pages while the upper-case source
// stays pinned. See ../docs/README.md for the two checkpoints.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "../streams.h"

uint64_t program_main(const struct launch *record, size_t length) {
    struct streams s;
    if (!discover(record, length, &s) || !s.input || !s.output || !s.diagnostics) return 1;
    bool logging = true;
    for (unsigned i = 0; i < 3; ++i) {
        struct transfer part = raw(RAW_READ, s.input, 0, 8);
        if (part.status || part.count != 8) return 2;
        // Write the two progress messages before their visible milestones.
        // After a loss, never retry. If CONT forgot the first failure,
        // no later operation could re-establish it and hide the bug.
        if (i < 2 && logging) {
            struct transfer log = raw(RAW_WRITE, s.diagnostics, 0x0a3141 + i * 0x100, 3);
            logging = log.status == OK && log.count == 3;
        }
        // Lowercase the eight ASCII letters, then keep entering the kernel.
        part = raw(RAW_WRITE, s.output, part.bytes | 0x2020202020202020ull, 8);
        if (part.status || part.count != 8) return 3;
        if (i < 2) {
            // Polling only on a timer tick would miss BREAK for this
            // entire interval. Each call rearms the one-shot timer.
            for (unsigned j = 0; j < 65536; ++j)
                if (raw(RAW_WRITE, s.output, 0, 0).status) return 4;
        }
    }
    return raw(RAW_READ, s.input, 0, 1).status == END ? 0 : 5;
}
