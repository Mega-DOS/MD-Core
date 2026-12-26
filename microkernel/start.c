// microkernel/start.c  |  Decide when the operator may see the first prompt.
//
// The loader has finished. kernel_entry owns the machine and calls the HAL
// in the order explained in docs/README.md. No process exists yet.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "../hal/hal.h"
#include "../monitor/monitor.h"

[[noreturn]] void kernel_entry(const struct handoff *boot, size_t bytes) {
    // The selected CPU entry has switched stacks. Keep this one
    // boot's growing evidence in the image's zero-filled data. Clearing
    // a large local here can make Clang call a C library memset.
    static struct machine state;

    // Set up a polled error path before changing processor state. The HAL
    // can now print STOP even if interrupt-driven input never comes up.
    serial_init();
    install_exceptions();
    if (bytes != sizeof *boot || boot->length != bytes || boot->magic != STAGE0
        || boot->version != HANDOFF_VERSION || boot->armed != ARMED) stop("unarmed or invalid handoff");
    if (!boot->device_bytes || boot->device_bytes > sizeof boot->device
        || !boot->file_bytes || boot->file_bytes > sizeof boot->file) stop("boot source");
    if (!memory_account(boot, (uintptr_t)boot, &board_memory, &state.memory)) stop("memory map");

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
