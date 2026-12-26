// programs/count.c  |  Read one granted stream and write its decimal length.
//
// An input-only launch returns success after reading to EOF. See
// docs/README.md for the monitor commands and raw stream calls.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "streams.h"

uint64_t program_main(const struct launch *record, size_t length) {
    struct streams s;
    if (!discover(record, length, &s) || !s.input) return 1;
    uint64_t total = 0;
    for (;;) {
        struct transfer part = raw(RAW_READ, s.input, 0, 8);
        if (part.status == END && !part.count) break;
        if (part.status != OK || !part.count || part.count > 8) return 2;
        total += part.count;
    }
    if (!s.output) return 0;
    // Generate digits from right to left, including one for zero.
    char digits[20];
    unsigned n = 0;
    do {
        digits[n++] = '0' + total % 10;
        total /= 10;
    } while (total);
    while (n) {
        struct transfer part = raw(RAW_WRITE, s.output, digits[--n], 1);
        if (part.status != OK || part.count != 1) return 3;
    }
    return 0;
}
