// boot/stage0.h  |  Describe what survives the switch from firmware to native code.
//
// Both sides share this layout in the same temporary PE image. See
// docs/README.md for the registers that carry it across the handoff.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stdint.h>
#include <stddef.h>

enum {
    PAGE = 4096, RAM_BYTES = 128 * 1024 * 1024,
    STACK_BYTES = MD_STACK_BYTES, MAP_BYTES = 8 * PAGE,
    STAGE0 = 0x30444d51, HANDOFF_VERSION = 3, ARMED = 1
};
static_assert(STACK_BYTES >= PAGE && STACK_BYTES % PAGE == 0);

// Only numeric values survive from the Graphics Output Protocol (GOP).
// A zero extent means no mode. The HAL must still check every field
// against the device before it can turn a physical address into a pointer.
struct video_mode {
    uint64_t base, bytes;
    uint32_t width, height, stride, format;
};

// This is a private in-memory agreement between loader.c and start.c.
// Magic, version and length identify its shape. Only this temporary loader
// sets ARMED for the Q35 monitor. We copy the path bytes before exit.
struct handoff {
    uint32_t magic, version, length, armed;
    uint64_t image, image_bytes, platform_table;
    uint64_t map_bytes, stride;
    uint32_t uefi_revision, firmware_revision;
    uint32_t map_version, device_bytes, file_bytes;
    uint16_t boot_current, have_current;
    uint8_t device[256], file[256], disk_guid[16];
    // UEFI whole-disk capacity and primary GPT header before exit.
    uint64_t disk_blocks;
    uint8_t disk_header[92];
    struct video_mode video;
    alignas(8) uint8_t map[MAP_BYTES];
};

// Both stacks grow downward. The x64 HAL skips the low page when
// building its mappings, so a small overrun faults instead of corrupting
// a neighbor. The reserved frame still counts against the image footprint.
struct stack {
    alignas(PAGE) uint8_t guard[PAGE], data[STACK_BYTES];
};

extern struct stack bootstrap;
[[noreturn]] void kernel_entry(const struct handoff *boot, size_t bytes);

// The known prefix of one EFI memory descriptor. Firmware can append
// fields or padding. Walk handoff.map by handoff.stride, never sizeof here.
struct region {
    uint32_t type, padding;
    uint64_t base, virtual_address, pages, attributes;
};
