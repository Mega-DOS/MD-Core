// programs/copy.c  |  Copy raw Stage 0 input to output without conversion.
//
// Only the three granted streams are visible here. Use explicit raw calls
// even for CR, LF and NUL. See docs/README.md for the prompt walkthrough.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "streams.h"

static uint64_t fail(uint32_t log, unsigned status, const char *message) {
    // Reporting is best effort. The transfer error determines our exit.
    if (log) {
        while (*message) {
            struct transfer t = raw(RAW_WRITE, log, *message++, 1);
            if (t.status != OK || t.count != 1) break;
        }
    }
    return status;
}

uint64_t program_main(const struct launch *record, size_t length) {
    struct streams s;
    if (!discover(record, length, &s)) return 1;
    if (!s.input) return fail(s.diagnostics, 1, "copy needs input\r\n");
    if (!s.output) return fail(s.diagnostics, 1, "copy needs output\r\n");

    for (;;) {
        struct transfer part = raw(RAW_READ, s.input, 0, 8);
        if (part.status == END && !part.count) return 0;
        if (part.status != OK || !part.count || part.count > 8)
            return fail(s.diagnostics, 2, "copy read failed\r\n");
        for (;;) {
            struct transfer write = raw(RAW_WRITE, s.output, part.bytes, part.count);
            if (write.status == FULL) return fail(s.diagnostics, 2, "copy output full\r\n");
            if (write.status != OK || !write.count || write.count > part.count)
                return fail(s.diagnostics, 2, "copy write failed\r\n");
            if (write.count == part.count) break;
            // Only confirmed progress can leave a retryable suffix.
            // A partial transfer is at most seven bytes, so no shift by 64.
            part.bytes >>= 8 * write.count;
            part.count -= write.count;
        }
    }
}
