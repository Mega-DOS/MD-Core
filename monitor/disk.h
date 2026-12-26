// monitor/disk.h  |  Match a native read against the temporary boot disk.
//
// Validate the selected Q35 boot partition. See ../driver/docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "../boot/stage0.h"
#include "../driver/nvme.h"

// Identify the first conflicting field and, for confirmed identities,
// the first byte that differs. Never include an unvalidated sector.
struct disk_conflict {
    const char *field;
    unsigned byte;
    uint8_t expected, observed;
};

bool identity_match(const struct handoff *boot, const struct nvme_report *report,
                    const struct nvme_identity *controller, uint16_t requester,
                    struct disk_conflict *conflict);
bool boot_match(const struct handoff *boot, const struct nvme_report *report,
                const struct nvme_identity *controller, uint64_t block, uint16_t requester,
                struct disk_conflict *conflict);
