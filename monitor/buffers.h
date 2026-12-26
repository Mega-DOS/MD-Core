// monitor/buffers.h  |  Reserve and inspect named monitor RAM.
//
// The single command loop owns this store. Clients keep an identity,
// never a pointer into reusable RAM. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stddef.h>
#include <stdint.h>

enum { BUFFER_COUNT = 16, NAME_LIMIT = 16, POOL_BYTES = 2 * 1024 * 1024 };
enum buffer_state { EMPTY, IN_USE, COMPLETE, INCOMPLETE };

// Zero is invalid. A new reservation gets a new number even when its
// name and every physical page happen to match a previous reservation.
typedef uint64_t buffer_id;
struct buffer_info {
    char name[NAME_LIMIT + 1];
    buffer_id id;
    size_t length, capacity;
    enum buffer_state state;
};

// Return NULL on success or a short operator diagnostic on failure.
// Creation accepts decimal bytes with an optional binary K or M suffix.
const char *buffer_create(const char *name, const char *capacity);
const char *buffer_drop(buffer_id id);
buffer_id buffer_find(const char *name);
bool buffer_describe(unsigned slot, struct buffer_info *out);
size_t buffer_free_bytes(void);
size_t buffer_capacity(buffer_id id);
// Only a finished producer has something to export. A diagnostic must
// stay visibly incomplete even when every recorded byte is delivered.
const char *buffer_export(buffer_id id, bool diagnostic, size_t *length);

// A producer starts once in an empty reservation. Finish even on failure
// so the monitor can retain an inspectable prefix without certifying it.
// Declare the minimum byte count up front. Pass zero for an unknown
// length or an empty result. buffer_begin returns NULL on success.
const char *buffer_begin(buffer_id id, size_t required);
// Check both destinations before starting either unknown-length stream.
const char *buffer_begin_pair(buffer_id output, buffer_id diagnostics);
// Copy a completed source to a checked origin in one dedicated scratch
// page. The caller supplies the real page base, never an operator pointer.
const char *buffer_place(buffer_id id, uint8_t *page, uintptr_t origin, size_t *length);
// Roll back a reservation only before the producer starts.
bool buffer_cancel_begin(buffer_id id);
bool buffer_append(buffer_id id, uint8_t byte);
bool buffer_finish(buffer_id id, bool success);
bool buffer_pin(buffer_id id, bool acquire);
bool buffer_read(buffer_id id, size_t offset, uint8_t *out);
