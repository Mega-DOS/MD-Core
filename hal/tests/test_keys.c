// hal/tests/test_keys.c  |  Replay translated PS/2 scan sequences on the host.
//
// Test byte boundaries the desktop key events cannot reliably reproduce,
// including lost input and simultaneous Shift keys. See ../docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include <assert.h>
#include <stdio.h>
#include "../keyboard.h"

int main(void) {
    struct keys keys = {};
    assert(decode_key(&keys, 0x23) == 'h');
    assert(decode_key(&keys, 0xa3) == NO_KEY);
    assert(decode_key(&keys, 0x2a) == NO_KEY);
    assert(decode_key(&keys, 0x36) == NO_KEY);
    assert(decode_key(&keys, 0xaa) == NO_KEY);
    assert(decode_key(&keys, 0x02) == '!');
    assert(decode_key(&keys, 0xb6) == NO_KEY);
    assert(decode_key(&keys, 0x02) == '1');

    // Print Screen includes a fake Shift. Pause includes a second E1.
    // Neither sequence can print characters or leave a modifier stuck.
    static const uint8_t special[] = {
        0xe0, 0x2a, 0xe0, 0x37, 0xe0, 0xb7, 0xe0, 0xaa,
        0xe1, 0x1d, 0x45, 0xe1, 0x9d, 0xc5, 0xe0, 0x48, 0xe0, 0xc8
    };
    for (unsigned i = 0; i < sizeof special; ++i)
        assert(decode_key(&keys, special[i]) == NO_KEY);
    assert(decode_key(&keys, 0x35) == '/');
    assert(decode_key(&keys, 0x0e) == '\b');
    assert(decode_key(&keys, 0xe0) == NO_KEY);
    assert(decode_key(&keys, 0x53) == 127);
    assert(decode_key(&keys, 0xe0) == NO_KEY);
    assert(decode_key(&keys, 0xd3) == NO_KEY);
    assert(decode_key(&keys, 0xe0) == NO_KEY);
    assert(decode_key(&keys, 0x1c) == '\r');

    // A failed byte must cancel prefix and modifier state together.
    assert(decode_key(&keys, 0x36) == NO_KEY);
    assert(decode_key(&keys, 0xe0) == NO_KEY);
    assert(decode_key(&keys, 0x00) == KEY_ERROR);
    assert(decode_key(&keys, 0x02) == '1');
    assert(decode_key(&keys, 0xff) == KEY_ERROR);
    puts("PS/2 scan codes, prefixes, modifiers and errors passed");
}
