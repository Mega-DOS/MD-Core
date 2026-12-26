// monitor/stream.h  |  Define the two destinations a monitor writer can use.
//
// Callers own the backing memory and track the produced length separately
// from the allocation. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "../hal/console.h"

// A null backing store selects COM1. A short memory write latches failure
// until the owner discards the result and starts a new stream.
struct stream {
    uint8_t *data;
    size_t capacity, length;
    bool failed;
};

bool put_byte(struct stream *stream, uint8_t byte);
