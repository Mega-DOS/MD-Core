// monitor/disk.h  |  Match a native read against the temporary boot disk.
//
// Validate the selected Q35 boot partition. See ../driver/docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "../boot/stage0.h"
#include "../driver/nvme.h"

bool identity_match(const struct handoff *boot, const struct nvme_report *report,
                    const struct nvme_identity *controller, uint16_t requester);
bool boot_match(const struct handoff *boot, const struct nvme_report *report,
                const struct nvme_identity *controller, uint64_t block, uint16_t requester);
