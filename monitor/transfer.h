// monitor/transfer.h  |  Give one transaction exclusive use of COM1.
//
// The caller admits a producer or checks the export state first. The
// transfer returns only when safe to prompt. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "buffers.h"

bool receive_upload(buffer_id id, bool after_cr, bool frames);
bool send_export(buffer_id id, size_t length, bool diagnostic, bool after_cr, bool frames);
