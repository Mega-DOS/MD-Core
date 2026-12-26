// boot/route.h | Describe verified boot-device path evidence.
//
// The parser accepts the bounded UEFI ACPI root, one PCI function, NVMe
// namespace, GPT partition and entire-path end node; it allocates nothing.
// See docs/README.md and the reference-machine M2 route constraints.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "stage0.h"

struct boot_route {
    uint32_t hid, uid;
    uint8_t device, function;
    uint32_t nsid, partition_number;
    uint8_t eui[8], partition_guid[16];
    uint64_t first_lba, sectors;
};

bool boot_route(const struct handoff *boot, struct boot_route *route);
