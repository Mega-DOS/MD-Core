// monitor/program.h | Validate and copy the Stage 0 executable subset.
// Validation stages bytes here before Process copies them to its RX page. The accepted
// PE32+ subset is deliberately smaller than general Windows executable PE.
// See docs/program.md. Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
#pragma once
#include <stdint.h>
#include "buffers.h"

// A successful image borrows this module's staging page until the next load.
// Process copies it into its own page before execution. A refusal clears out.
struct program_image {
    const uint8_t *code;
    size_t length;
    unsigned entry;
};
const char *program_load(buffer_id id, struct program_image *out);
