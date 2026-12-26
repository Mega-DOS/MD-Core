// boot/map.h  |  Decode the saved firmware map without calling firmware.
//
// Only the adapter interprets UEFI type numbers and runtime attributes.
// The monitor may also display the raw fields. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include "stage0.h"

enum backing { CONVENTIONAL, LOADER, RETAINED, RESERVED, DEVICE };
size_t map_count(const struct handoff *boot);
struct span;
void map_entry(const struct handoff *boot, size_t index, struct region *out);
bool map_extent(const struct handoff *boot, size_t index, struct span *range, enum backing *owner);

// Before exit, bound the tree by one firmware allocation. No access
// to the tree itself is allowed until the complete map has passed.
size_t map_tree_bytes(const struct handoff *boot);

// Query only after accounting has proved disjoint, non-wrapping extents.
// External apertures must match one full descriptor on these boards.
enum firmware_use { ACPI_TABLE, RESERVED_WINDOW, MMIO_WINDOW };
bool map_confirms(const struct handoff *boot, uint64_t base, uint64_t bytes, enum firmware_use use);
