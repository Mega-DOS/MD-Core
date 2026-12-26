// hal/q35/firmware.h  |  Check COM1 presence and select the ACPI 2.0 root.
//
// Include after the CPU port helpers. The GUID halves are little-endian.
// See ../../boot/docs/README.md for the emergency display path.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "uart_io.h"

// Firmware still owns the UART. A single read of LSR (COM1 + 5)
// can reveal a floating bus without resetting a FIFO or changing DLAB.
// Reading LSR may acknowledge BREAK. Input belongs to firmware until
// the native probe drops stale events and arms the monitor.
static inline bool console_absent(void) {
    return uart_absent(COM1_PORT);
}

#define PLATFORM_GUID_LOW 0x11d3e4f18868e871ULL
#define PLATFORM_GUID_HIGH 0x81883cc7800022bcULL
#define BOOT_MONITOR 1

// The loader preserves the ACPI root for checked access after exit.
static inline bool platform_prepare(struct handoff *boot, bool retry) {
    (void)retry;
    return boot->platform_table != 0;
}
