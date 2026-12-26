// monitor/hex.h  |  Parse monitor addresses and hand-entered bytes.
//
// Input is a terminated ASCII string from one editor. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "buffers.h"

bool parse_hex(const char *s, uintptr_t *out);
const char *put_hex(buffer_id id, const char *value);
