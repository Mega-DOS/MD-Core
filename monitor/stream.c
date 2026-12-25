// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
#include "stream.h"

bool put_byte(struct stream *stream, uint8_t byte) {
    if (stream->data == NULL) {
        serial_write(byte);
    } else {
        if (stream->failed || stream->length >= stream->capacity) {
            stream->failed = true;
            return false;
        }
        stream->data[stream->length++] = byte;
    }
    return true;
}
