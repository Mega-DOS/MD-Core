// hal/keys.c  |  Translate PS/2 key presses into monitor input.
//
// US layout, translated scan set 1. One byte can be a prefix or a
// release rather than a character. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "keyboard.h"

// Each position is a physical key number. Zero slots are unsupported.
// Letters stay lowercase here. Both input paths fold case in the monitor.
static const char plain[] =
    "\0\0" "1234567890-=" "\b\0"  // 00..0f
    "qwertyuiop[]\r\0as"          // 10..1f
    "dfghjkl;'`"                   // 20..29
    "\0\\zxcv"                    // 2a..2f
    "bnm,./\0*\0 ";               // 30..39
static const char shifted[] =
    "\0\0" "!@#$%^&*()_+" "\b\0"
    "qwertyuiop{}\r\0as"
    "dfghjkl:\"~"
    "\0|zxcv"
    "bnm<>?\0*\0 ";
static_assert(sizeof plain == 0x3b && sizeof shifted == sizeof plain);

int decode_key(struct keys *keys, uint8_t scan) {
    // A controller error or keyboard overrun loses our place in the
    // sequence. Mark this entire command invalid through the next Return.
    if (scan == 0 || scan == 0xff) {
        keys->pause = keys->shift = 0;
        keys->extended = false;
        return KEY_ERROR;
    }
    // Pause is E1 followed by five bytes. E0 qualifies just one byte,
    // including the synthetic Shift bytes used by Print Screen.
    if (keys->pause) {
        --keys->pause;
        return NO_KEY;
    }
    if (scan == 0xe1) {
        keys->pause = 5;
        keys->extended = false;
        return NO_KEY;
    }
    if (scan == 0xe0) {
        keys->extended = true;
        return NO_KEY;
    }
    if (keys->extended) {
        keys->extended = false;
        if (scan == 0x53) return 127;  // Delete
        if (scan == 0x1c) return '\r'; // keypad Enter
        return NO_KEY;
    }

    // A release repeats the key number with bit 7 set. Track the two
    // Shift keys independently so releasing one can leave the other down.
    unsigned key = scan & 0x7f;
    bool release = scan & 0x80;
    if (key == 0x2a || key == 0x36) {
        unsigned bit = key == 0x2a ? 1 : 2;
        if (release) keys->shift &= ~bit;
        else keys->shift |= bit;
        return NO_KEY;
    }
    if (release || key >= sizeof plain || !plain[key]) return NO_KEY;
    return keys->shift ? shifted[key] : plain[key];
}
