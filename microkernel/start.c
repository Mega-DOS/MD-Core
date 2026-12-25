// microkernel/start.c  |  Decide when the operator may see the first prompt.
//
// The loader has finished. kernel_entry owns the machine and calls the HAL
// in the order explained in docs/README.md. No process exists yet.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "../hal/hal.h"
#include "../monitor/monitor.h"

// Account for frames before using any "free" memory. The temporary image
// needs no allocator. We can leave every firmware region untouched and
// still tell the operator how much RAM the firmware called conventional.
static void account(const struct handoff *boot, struct machine *state) {
    if (!boot->device_bytes || boot->device_bytes > sizeof boot->device
        || !boot->file_bytes || boot->file_bytes > sizeof boot->file)
        stop("boot source");
    // The stride is the byte distance between descriptors. Check it before
    // dividing, advancing or copying. A partial last record is an error.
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
        // last is the first byte AFTER the previous region. Gaps are fine.
        // Check the multiplication and addition before computing the new end.
        if (d.base % PAGE || d.base < last || !d.pages
            || d.pages > (UINT64_MAX - d.base) / PAGE) stop("memory map");
        last = d.base + d.pages * PAGE;
        // This fixed board has one low RAM bank with legacy holes.
        // Reserved PCI windows and firmware flash sit above it.
        if (d.type >= 1 && d.type <= 10) ram_end = last;
        // Type 7 is ordinary RAM. Attribute bit 63 reserves runtime storage.
        if (d.type == 7 && !(d.attributes >> 63)) {
            state->free_pages += d.pages;
        }
        // Only the intersection with [image, end) belongs to us. A loader
        // descriptor may extend beyond it, or cover just one part of it.
        // Require type 1 (loader code) or 2 (loader data) for every part.
        uint64_t end = boot->image + boot->image_bytes;
        if (last > boot->image && d.base < end) {
            if (d.type != 1 && d.type != 2) stop("image ownership");
            uint64_t start = d.base > boot->image ? d.base : boot->image;
            image_pages += ((last < end ? last : end) - start) / PAGE;
        }
    }
    if (ram_end != RAM_BYTES) stop("expected 128 MiB");
    // Disjoint records plus an exact page count also rule out any gaps
    // inside the image, even when firmware split it into several regions.
    if (image_pages != boot->image_bytes / PAGE) stop("image coverage");
    state->image_pages = image_pages;
}

[[noreturn]] void kernel_entry(const struct handoff *boot, size_t bytes) {
    // enter in boot/efi.S has already switched stacks. Keep this one
    // boot's growing evidence in the image's zero-filled data. Clearing
    // a large local here can make Clang call a C library memset.
    static struct machine state;

    // Set up a polled error path before changing processor state. The HAL
    // can now print STOP even if interrupt-driven input never comes up.
    serial_init();
    install_exceptions();
    if (bytes != sizeof *boot || boot->length != bytes || boot->magic != STAGE0
        || boot->version != HANDOFF_VERSION || boot->armed != ARMED) stop("unarmed or invalid handoff");
    account(boot, &state);

    // The controller registers are reachable through the inherited map.
    // Stop the device before we replace that map and lose those addresses.
    contain_devices(&state);

    // No process or operator runs until the device has demonstrated
    // both a permitted write and the loss of that permission. The HAL
    // resets on failure, keeping all possibly reachable pages reserved.
    prove_dma(&state);
    protect_image(boot, &state);

    // Only the new map and IDT together make console interrupts safe.
    // Accept local commands only where the operator can see the prompt.
    route_console(state.screen.pixels != NULL);
    monitor(boot, &state);
}
