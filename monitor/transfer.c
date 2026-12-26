// monitor/transfer.c  |  Move a named artifact over raw COM1.
//
// Between READY (or INCOMPLETE DUMP) and the next prompt, this code owns
// the wire. No frame byte goes to a line editor or the display. See
// serial-protocol.md for examples and docs/README.md for the walkthrough.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "transfer.h"
#include "../hal/console.h"

enum { SOH = 1, STX, ETX, EOT, ENQ, ACK, NAK = 0x15 };
enum { FS = 0x1c, GS, RS, US, CHUNK = 4096 };
static const char hex[] = "0123456789ABCDEF";

// The reflected polynomial processes the low bit first. Start with all
// bits set and complement once at the end of each frame or whole file.
static uint32_t update(uint32_t crc, uint8_t byte) {
    crc ^= byte;
    for (unsigned i = 0; i < 8; ++i)
        crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
    return crc;
}

static void ready(const char *reply, bool frames) {
    while (*reply) serial_write(*reply++);
    const char *end = frames ? " FRAMES\r\n" : "\r\n";
    while (*end) serial_write(*end++);
}

static int first_byte(bool after_cr) {
    // The editor submits on CR. Consume only its optional LF, once.
    // Every subsequent byte belongs to the frame or an acknowledgement.
    int byte = serial_read();
    return after_cr && byte == '\n' ? serial_read() : byte;
}

static void recover(void) {
    do {
        serial_write(NAK);
        // An ENQ on the old connection is untrustworthy. An unexpected
        // first event on the replacement connection poisons it too.
    } while (serial_after_reset() != ENQ);
    serial_write(ACK); // Acknowledge the new link only.
}

// Size and sequence fields are decimal on the wire. Include the original
// digits in a frame CRC, even leading zeros. The outer file checksum covers
// only payload, so the outer fields use a null CRC pointer.
static bool read_count(int end, size_t limit, size_t *count, uint32_t *crc) {
    int byte = serial_read();
    size_t value = 0;
    do {
        if (byte < '0' || byte > '9') return false;
        size_t digit = byte - '0';
        // Check before multiplying so a huge decimal field cannot wrap.
        if (digit > limit || value > (limit - digit) / 10) return false;
        value = value * 10 + digit;
        if (crc) *crc = update(*crc, byte);
        byte = serial_read();
    } while (byte != end);
    *count = value;
    return true;
}

static bool send_count(size_t value, uint32_t *crc) {
    // Division yields the least significant digit first. Reverse the
    // digits on output, including a single '0' for an empty artifact.
    uint8_t digits[20]; // Enough for every unsigned 64-bit count.
    unsigned n = 0;
    do {
        digits[n++] = '0' + value % 10;
        value /= 10;
    } while (value);
    while (n) {
        uint8_t digit = digits[--n];
        if (!serial_write_data(digit)) return false;
        if (crc) *crc = update(*crc, digit);
    }
    return true;
}

static bool read_crc(uint32_t state) {
    uint32_t crc = ~state;
    for (unsigned i = 0; i < 8; ++i) {
        if (serial_read() != hex[crc >> 28]) return false;
        crc <<= 4;
    }
    return true;
}

static bool send_crc(uint32_t state) {
    uint32_t crc = ~state;
    for (unsigned i = 0; i < 8; ++i) {
        if (!serial_write_data(hex[crc >> 28])) return false;
        crc <<= 4;
    }
    return true;
}

// A plain frame can use any part of the reservation. Inside a file the
// total count tells us the exact size to expect for each record.
static bool receive_frame(buffer_id id, bool after_cr, size_t limit, uint32_t *whole) {
    if (first_byte(after_cr) != SOH) return false;
    size_t length;
    uint32_t crc = UINT32_MAX;
    if (!read_count(STX, limit, &length, &crc) || (whole && length != limit)) return false;
    crc = update(crc, STX);
    for (size_t i = 0; i < length; ++i) {
        // Narrowing before this check would turn BREAK into an ordinary
        // FF. All 256 real bytes are data, even FS, ETX or a prompt.
        int byte = serial_read();
        if (byte < 0 || !buffer_append(id, byte)) return false;
        if (whole) *whole = update(*whole, byte);
        crc = update(crc, byte);
    }
    return serial_read() == ETX && read_crc(crc) && serial_read() == EOT;
}

// FS total GS opens a file. RS number US precedes each complete frame.
// The adapter waits for permission before sending each record or trailer.
// A prefix can contain many correct frames and still be incomplete.
static bool receive_frames(buffer_id id, bool after_cr) {
    size_t left;
    if (first_byte(after_cr) != FS || !read_count(GS, buffer_capacity(id), &left, NULL))
        return false;
    uint32_t whole = UINT32_MAX;
    for (size_t index = 0; left; ++index) {
        serial_write(ACK);
        size_t number, count = left < CHUNK ? left : CHUNK;
        if (serial_read() != RS || !read_count(US, index, &number, NULL) || number != index)
            return false;
        if (!receive_frame(id, false, count, &whole)) return false;
        left -= count;
    }
    serial_write(ACK);
    return serial_read() == GS && read_crc(whole) && serial_read() == FS;
}

bool receive_upload(buffer_id id, bool after_cr, bool frames) {
    ready("READY LOAD", frames);
    bool valid = frames ? receive_frames(id, after_cr)
                        : receive_frame(id, after_cr, buffer_capacity(id), NULL);
    // Retain the diagnostic prefix before sending any recovery traffic.
    bool complete = buffer_finish(id, valid);
    if (complete) serial_write(ACK);
    else recover();
    return complete;
}

static bool send_frame(buffer_id id, size_t offset, size_t length, uint32_t *whole) {
    uint32_t crc = UINT32_MAX;
    if (!serial_write_data(SOH) || !send_count(length, &crc) || !serial_write_data(STX))
        return false;
    crc = update(crc, STX);
    for (size_t i = 0; i < length; ++i) {
        uint8_t byte;
        if (!buffer_read(id, offset + i, &byte) || !serial_write_data(byte)) return false;
        if (whole) *whole = update(*whole, byte);
        crc = update(crc, byte);
    }
    return serial_write_data(ETX) && send_crc(crc) && serial_write_data(EOT);
}

static bool send_frames(buffer_id id, size_t length, bool after_cr) {
    if (!serial_write_data(FS) || !send_count(length, NULL) || !serial_write_data(GS)
        || first_byte(after_cr) != ACK) return false;
    uint32_t whole = UINT32_MAX;
    for (size_t offset = 0; offset < length; offset += CHUNK) {
        size_t left = length - offset;
        if (!serial_write_data(RS) || !send_count(offset / CHUNK, NULL) ||
            !serial_write_data(US)) return false;
        if (!send_frame(id, offset, left < CHUNK ? left : CHUNK, &whole)
            || serial_read() != ACK) return false;
    }
    // The final checksum follows the last record, so sending the file
    // reads each produced byte just once and needs no second RAM buffer.
    return serial_write_data(GS) && send_crc(whole) && serial_write_data(FS)
        && serial_read() == ACK;
}

bool send_export(buffer_id id, size_t length, bool diagnostic, bool after_cr, bool frames) {
    ready(diagnostic ? "INCOMPLETE DUMP" : "READY SAVE", frames);
    bool sent = frames ? send_frames(id, length, after_cr)
                       : send_frame(id, 0, length, NULL) && first_byte(after_cr) == ACK;
    // A failure only cancels this delivery. Neither outcome alters the
    // source buffer, so even a fully acknowledged DUMP stays incomplete.
    if (!sent) recover();
    return sent;
}
