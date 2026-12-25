// monitor/transfer.h  |  Hand COM1 to one binary receiver.
//
// The caller reserves an empty buffer before entering. The receiver
// finishes it and returns only when safe to prompt. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "buffers.h"

bool receive_upload(buffer_id id, bool after_cr);
