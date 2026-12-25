// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
#include "../hal/hal.h"
#include "../monitor/monitor.h"

static void account(const struct handoff *boot, struct machine *state) {
    if (!boot->device_bytes || boot->device_bytes > sizeof boot->device
        || !boot->file_bytes || boot->file_bytes > sizeof boot->file)
        stop("boot source");
    if (boot->map_version != 1 || boot->stride < sizeof(struct region)
        || boot->stride > boot->map_bytes || boot->map_bytes > MAP_BYTES
        || boot->map_bytes % boot->stride || (boot->stride & 7)
        || ((boot->image | boot->image_bytes) % PAGE) || boot->image >= RAM_BYTES
        || !boot->image_bytes || boot->image_bytes > RAM_BYTES - boot->image)
        stop("handoff extents");

    uint64_t last = 0, image_pages = 0, ram_end = 0;
    for (uint64_t i = 0; i < boot->map_bytes; i += boot->stride) {
        struct region d;
        __builtin_memcpy(&d, boot->map + i, sizeof d);
        if (d.base % PAGE || d.base < last || !d.pages
            || d.pages > (UINT64_MAX - d.base) / PAGE) stop("memory map");
        last = d.base + d.pages * PAGE;
        // This fixed board has one low RAM bank with legacy holes.
        // Reserved PCI windows and firmware flash sit above it.
        if (d.type >= 1 && d.type <= 10) ram_end = last;
        if (d.type == 7 && !(d.attributes >> 63)) {
            state->free_pages += d.pages;
        }
        uint64_t end = boot->image + boot->image_bytes;
        if (last > boot->image && d.base < end) {
            if (d.type != 1 && d.type != 2) stop("image ownership");
            uint64_t start = d.base > boot->image ? d.base : boot->image;
            image_pages += ((last < end ? last : end) - start) / PAGE;
        }
    }
    if (ram_end != RAM_BYTES) stop("expected 128 MiB");
    if (image_pages != boot->image_bytes / PAGE) stop("image coverage");
    state->image_pages = image_pages;
}

[[noreturn]] void kernel_entry(const struct handoff *boot, size_t bytes) {
    struct machine state = {};
    serial_init();
    install_exceptions();
    if (bytes != sizeof *boot || boot->length != bytes || boot->magic != STAGE0
        || boot->version != 1 || boot->armed != ARMED) stop("unarmed or invalid handoff");
    account(boot, &state);
    contain_devices(&state);
    protect_image(boot, &state);
    route_serial();
    monitor(boot, &state);
}
