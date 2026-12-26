// boot/route.h | Describe verified boot-device path evidence.
//
// The parser accepts the bounded Q35 UEFI root, one PCI function, NVMe
// namespace, GPT partition and entire-path end node; it allocates nothing.
// See boot/docs/README.md and the reference-machine M2 route constraints.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "stage0.h"

struct boot_route {
    uint16_t segment;
    uint8_t bus, device, function;
    uint32_t nsid, partition_number;
    uint8_t eui[8], partition_guid[16];
    uint64_t first_lba, sectors;
};

bool boot_route(const struct handoff *boot, struct boot_route *route);
