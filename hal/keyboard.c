// hal/keyboard.c  |  Take over the optional Q35 i8042 keyboard port.
//
// Only the armed Stage 0 monitor uses this path. The CPU polls with
// interrupts masked and sleeps on IRQ1. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "keyboard.h"
#include "cpu.h"

// Reads of 0x64 return status. Writes there give the controller a command.
// Port 0x60 carries both controller data and bytes to/from the keyboard.
enum { DATA = 0x60, STATUS = 0x64, FULL = 1, BUSY = 2, AUX = 0x20, ERROR = 0xc0 };
static bool enabled;
static struct keys keys;

static bool send(uint16_t port, uint8_t value) {
    // Never wait indefinitely for an optional device. On Q35 an absent
    // controller reads as 0xff, including the busy bit.
    for (unsigned i = 0; i < 10000; ++i) {
        uint8_t status = in8(STATUS);
        if (status == 0xff) return false;
        if (!(status & BUSY)) {
            out8(port, value);
            return true;
        }
    }
    return false;
}

static bool acknowledged(uint8_t command) {
    if (!send(DATA, command)) return false;
    for (unsigned i = 0; i < 10000; ++i) {
        uint8_t status = in8(STATUS);
        if (status & (ERROR | AUX)) return false;
        if (status & FULL) return in8(DATA) == 0xfa;
    }
    return false;
}

bool keyboard_init(void) {
    // Stop both ports and discard inherited keystrokes. A key meant for
    // the firmware menu must never enter a privileged monitor command.
    if (!send(STATUS, 0xad) || !send(STATUS, 0xa7)) return false;
    for (unsigned i = 0; i < 64 && (in8(STATUS) & FULL); ++i) in8(DATA);
    if (in8(STATUS) & FULL) return false;

    // Command 0x60 makes the next DATA write the controller configuration.
    // Disable the mouse (bit 5), preserve the initialized system flag
    // (bit 2), enable the first port and leave IRQs and translation off.
    // The keyboard itself responds FA to each accepted command or argument.
    if (!send(STATUS, 0x60) || !send(DATA, 0x24)
        || !acknowledged(0xf5)                    // stop scanning
        || !acknowledged(0xf0) || !acknowledged(2) // select scan set 2
        || !acknowledged(0xf4)) return false;     // start scanning

    // Translate set 2 to set 1 (bit 6) and assert IRQ1 on input (bit 0).
    enabled = send(STATUS, 0x60) && send(DATA, 0x65);
    return enabled;
}

int keyboard_poll(void) {
    if (!enabled) return NO_KEY;
    for (;;) {
        uint8_t status = in8(STATUS);
        if (!(status & FULL)) return NO_KEY;
        if (status == 0xff) {
            enabled = false;
            return KEY_ERROR;
        }
        uint8_t scan = in8(DATA);
        if (status & AUX) continue;
        // Drain prefixes and releases before sleeping. The controller may
        // already have another byte queued with no new edge to wake us.
        int key = decode_key(&keys, status & ERROR ? 0 : scan);
        if (key != NO_KEY) return key;
    }
}
