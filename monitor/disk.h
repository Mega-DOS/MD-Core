// monitor/disk.h  |  Match a native read against the temporary boot disk.
//
// Use only on the single-partition Q35 fixture. See ../driver/docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "../boot/stage0.h"
#include "../boot/route.h"
#include "../driver/nvme.h"

bool boot_match(const struct handoff *boot, const struct nvme_report *report,
                const char *serial, uint64_t block, uint16_t requester);
