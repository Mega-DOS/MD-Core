// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
#pragma once
#include <stdint.h>
#include <stddef.h>

enum {
    PAGE = 4096, RAM_BYTES = 128 * 1024 * 1024,
    STACK_BYTES = MD_STACK_BYTES, MAP_BYTES = 8 * PAGE,
    STAGE0 = 0x30444d51, ARMED = 1
};
static_assert(STACK_BYTES >= PAGE && STACK_BYTES % PAGE == 0);

// Private to this Q35 test image. See boot/README.md.
struct handoff {
    uint32_t magic, version, length, armed;
    uint64_t image, image_bytes, rsdp;
    uint64_t map_bytes, stride;
    uint32_t map_version, device_bytes, file_bytes;
    uint16_t boot_current, have_current;
    uint8_t device[256], file[256], disk_guid[16];
    alignas(8) uint8_t map[MAP_BYTES];
};

struct stack {
    alignas(PAGE) uint8_t guard[PAGE], data[STACK_BYTES];
};

extern struct stack bootstrap;
[[noreturn]] void kernel_entry(const struct handoff *boot, size_t bytes);

struct region {
    uint32_t type, padding;
    uint64_t base, virtual_address, pages, attributes;
};
