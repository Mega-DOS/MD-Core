// hal/virt/tree.h  |  Facts that survive the firmware device tree.
//
// Byte ranges only. No string, node or mapping in this result depends
// on the original blob. See ../../boot/docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "../../microkernel/memory.h"

struct virt_resources {
    struct memory_profile memory;
    struct span uart;
};

bool virt_tree(const uint8_t *tree, size_t available, struct virt_resources *out);
