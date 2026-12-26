// monitor/hex.c  |  Decode hex addresses and complete byte pairs.
//
// The single command loop keeps the input stable across both passes.
// See docs/README.md for the distinction between PUT and POKE.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "hex.h"

static unsigned hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return 16; // Not a hexadecimal digit.
}

bool parse_hex(const char *s, uintptr_t *out) {
    uintptr_t result = 0;
    if (!s || !*s) return false;
    while (*s) {
        unsigned digit = hex_digit(*s);
        if (digit == 16) return false;
        // Reject before shifting in another digit. A wrapped address
        // could otherwise look like a perfectly valid scratch address.
        if (result > UINTPTR_MAX / 16) return false;
        result = result * 16 + digit;
        ++s;
    }
    *out = result;
    return true;
}

static const char *skip_spaces(const char *s) {
    while (*s == ' ') ++s;
    return s;
}

const char *put_hex(buffer_id id, const char *value) {
    const char *start = skip_spaces(value);
    bool empty = *start == '-' && !*skip_spaces(start + 1);
    if (!*start) return "Expected hex byte pairs";

    // Skip separators only after both halves of a byte. The terminating
    // zero is also an invalid second digit, so an odd tail stops here.
    size_t count = 0;
    if (!empty) {
        for (const char *s = start; *s; s = skip_spaces(s + 2)) {
            if (hex_digit(s[0]) == 16 || hex_digit(s[1]) == 16)
                return "Expected hex byte pairs";
            ++count;
        }
    }
    // Admission checks capacity and ownership before changing any byte.
    const char *error = buffer_begin(id, count);
    if (error) return error;
    const char *s = start;
    for (size_t i = 0; i < count; ++i) {
        uint8_t byte = (hex_digit(s[0]) << 4) | hex_digit(s[1]);
        if (!buffer_append(id, byte)) break;
        s = skip_spaces(s + 2);
    }
    return buffer_finish(id, true) ? NULL : "Incomplete output";
}
