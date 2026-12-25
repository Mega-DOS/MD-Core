// monitor/transfer.c  |  Receive one counted frame and recover COM1.
//
// Only this code reads the serial link between READY and the next prompt.
// See serial-protocol.md for the wire format and docs/README.md for the
// path from a UART condition to an incomplete buffer.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "transfer.h"
#include "../hal/hal.h"

enum { SOH = 1, STX, ETX, EOT, ENQ, ACK, NAK = 0x15 };

// Update the transmission checksum one byte at a time. The reflected
// polynomial processes the low bit first. We need no second payload copy.
static uint32_t update(uint32_t crc, uint8_t byte) {
    crc ^= byte;
    for (unsigned i = 0; i < 8; ++i)
        crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
    return crc;
}

static bool frame(buffer_id id, bool after_cr) {
    // The editor submits on CR. Consume only its optional LF. Searching
    // for SOH anywhere else would silently skip a corrupt frame start.
    int byte = serial_read();
    if (after_cr && byte == '\n') byte = serial_read();
    if (byte != SOH) return false;

    size_t length = 0, limit = buffer_capacity(id);
    uint32_t crc = UINT32_MAX;
    byte = serial_read();
    do {
        if (byte < '0' || byte > '9') return false;
        size_t digit = byte - '0';
        // Check against the reservation before either operation can wrap.
        if (digit > limit || length > (limit - digit) / 10) return false;
        length = length * 10 + digit;
        crc = update(crc, byte);
        byte = serial_read();
    } while (byte != STX);
    crc = update(crc, STX);

    // A line condition is negative. Narrowing to uint8_t before checking
    // it would turn BREAK into an ordinary FF. All 256 values are legal,
    // including ETX, ENQ, a prompt and the text of a privileged command.
    for (size_t i = 0; i < length; ++i) {
        byte = serial_read();
        if (byte < 0 || !buffer_append(id, byte)) return false;
        crc = update(crc, byte);
    }

    // Compare the eight uppercase checksum digits in transmission order.
    // Even a perfect match cannot finish a frame missing its final EOT.
    if (serial_read() != ETX) return false;
    crc ^= UINT32_MAX;
    for (unsigned i = 0; i < 8; ++i) {
        if (serial_read() != "0123456789ABCDEF"[crc >> 28]) return false;
        crc <<= 4;
    }
    return serial_read() == EOT;
}

bool receive_upload(buffer_id id, bool after_cr) {
    const char *ready = "READY LOAD\r\n";
    while (*ready) serial_write(*ready++);

    // Finish exactly once, before any recovery traffic. The retained
    // prefix is diagnostic even if only the final checksum digit was bad.
    bool complete = buffer_finish(id, frame(id, after_cr));
    if (!complete) {
        do {
            serial_write(NAK);
            // Even a correct ENQ on the old connection is untrustworthy.
            // An unexpected first event on the new one poisons it too.
        } while (serial_after_reset() != ENQ);
    }
    // After recovery this acknowledges the fresh link only. The caller
    // emits the usual prompt and never changes the buffer's state again.
    serial_write(ACK);
    return complete;
}
