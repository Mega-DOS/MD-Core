// hal/keyboard.h  |  Decode the Q35 first PS/2 port for the armed monitor.
//
// The controller translates scan set 2 to set 1. Separating scan bytes
// from port reads lets host tests replay sequences. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stdint.h>

struct keys {
    uint8_t shift, pause;
    bool extended;
};

enum { NO_KEY = -3, KEY_ERROR = -4 };
int decode_key(struct keys *keys, uint8_t scan);
bool keyboard_init(void);
int keyboard_poll(void);
