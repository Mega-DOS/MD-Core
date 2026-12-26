// monitor/tests/test_program.c  |  Try a different program layout on the host.
//
// Feed real monitor buffers to the bounded loader. Never enter the bytes.
// See ../docs/program.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include <assert.h>
#include <stdio.h>
#include "../program.h"
#include "../target.h"

// Synthetic layout. Even a matching image has no authority on a CPU
// without a user entry path. The second build exercises that refusal.
const struct program_target program_target = {
    .enabled = ENABLE_ENTRY, .machine = 0xaa64, .subsystem = 1,
    .base = 0x50000000, .text_rva = 4096, .entry_alignment = 4
};

static void try_image(const uint8_t *data, size_t length, bool valid) {
    assert(!buffer_create("TEST", "4K"));
    buffer_id id = buffer_find("TEST");
    assert(!buffer_begin(id, length));
    for (size_t i = 0; i < length; i++) assert(buffer_append(id, data[i]));
    assert(buffer_finish(id, true));
    struct program_image result;
    const char *error = program_load(id, &result);
    if (valid && ENABLE_ENTRY) {
        assert(!error && result.code && result.entry == 0 && result.length == 7);
    } else {
        assert(error && !result.code && !result.length);
    }
    assert(!buffer_drop(id));
}

int main(int argc, char **argv) {
    assert(argc == 2);
    FILE *file = fopen(argv[1], "rb");
    uint8_t data[1024];
    assert(file && fread(data, 1, sizeof data, file) == sizeof data);
    fclose(file);
    try_image(data, sizeof data, false);
    // Machine starts at 0x84. Change the high byte of the little-endian
    // field from 0x8664 (AMD64) to 0xaa64 (ARM64).
    data[0x85] = 0xaa;
    try_image(data, sizeof data, false); // Wrong placement.
    // The optional header starts at 0x98. Byte 3 of ImageBase (+24)
    // moves 0x40000000 to 0x50000000 without changing the code.
    enum { OPTIONAL = 0x98, ENTRY = OPTIONAL + 16, SUBSYSTEM = OPTIONAL + 68 };
    data[OPTIONAL + 24 + 3] = 0x50;
    try_image(data, sizeof data, true);
    try_image(data, sizeof data - 1, false);
    data[ENTRY] = 1;
    try_image(data, sizeof data, false); // Inside code but misaligned.
    data[ENTRY] = 0;
    data[SUBSYSTEM] = 10;
    try_image(data, sizeof data, false); // EFI application.
}
