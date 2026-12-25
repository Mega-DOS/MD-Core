// monitor/program.h | Validate and copy the Stage 0 executable subset.
// The caller supplies one private, page-aligned RX backing page. The accepted
// PE32+ subset is deliberately smaller than general Windows executable PE.
// See docs/program.md. Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
#pragma once
#include <stdint.h>
#include "buffers.h"

// Copy the complete initialized .text section into code and return its entry
// offset. The page is cleared first. NULL means success; otherwise return a
// printable refusal reason. No buffer is retained after this call.
const char *program_load(buffer_id id, uint8_t *code, unsigned *entry);
