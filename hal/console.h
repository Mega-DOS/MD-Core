// hal/console.h  |  Provide the monitor with input, output and control.
//
// The armed console can stop or surrender the machine. No saved register
// layout crosses this interface. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "../boot/stage0.h"

struct machine;
void serial_write(uint8_t byte);
// During binary output, stop the sender on a latched line condition.
bool serial_write_data(uint8_t byte);
// Widen input to int so every byte (including 00 and FF) remains data.
// Negative values are out-of-band line conditions from the UART.
enum { SERIAL_BREAK = -1, SERIAL_ERROR = -2 };
// A keyboard Enter and a serial CR have the same byte value but belong
// to separate command lines. Keep the source attached through dispatch.
enum source { COM1, KEYBOARD };
struct input { enum source source; int byte; };
struct input console_read(void);
// While a transfer owns the console, ignore local typing. On a failed
// transfer, wait for the Q35 adapter to replace the entire byte stream.
int serial_read(void);
int serial_after_reset(void);
[[noreturn]] void stop(const char *reason);
// Armed Stage 0 monitor only. The trusted page and operator address are distinct.
[[noreturn]] void raw_handoff(const struct machine *state, uintptr_t page, uintptr_t entry);
