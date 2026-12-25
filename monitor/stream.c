// monitor/stream.c  |  Send a byte to COM1 or append it to a fixed memory span.
//
// Keep a failed write visible even if a later operation would fit.
// See docs/README.md for the TEST FAIL example.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "stream.h"

bool put_byte(struct stream *stream, uint8_t byte) {
    if (stream->data == NULL) {
        serial_write(byte);
    } else {
        // Check before incrementing length. A failed append preserves the
        // last valid byte and the exact amount a diagnostic could recover.
        if (stream->failed || stream->length >= stream->capacity) {
            stream->failed = true;
            return false;
        }
        stream->data[stream->length++] = byte;
    }
    return true;
}
