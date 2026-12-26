// hal/virt/binding.c  |  Retain the Arm board description across UEFI exit.
//
// One CPU, one loader image. Never read the transient device tree again
// after preparing the board. See ../../boot/docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "firmware.h"
#include "../../boot/map.h"

// Owned by the same retained image as the bootstrap stack. The native
// refusal path can use the validated console even for a bad record version.
static struct virt_resources board;
static bool prepared;

static bool uart_conflict(struct span window) {
    return board.uart.base < window.base + window.bytes
        && window.base < board.uart.base + board.uart.bytes;
}

bool platform_prepare(struct handoff *boot, bool retry) {
    if (!retry) {
        prepared = false;
        size_t available = map_tree_bytes(boot);
        // Limit work even if firmware supplied a much larger allocation.
        enum { MAX_TREE_BYTES = 2 * 1024 * 1024 };
        if (available > MAX_TREE_BYTES) available = MAX_TREE_BYTES;
        if (!available || !virt_tree((const uint8_t *)boot->platform_table, available, &board))
            return false;
        boot->platform_table = 0;
    } else if (!prepared || boot->platform_table) return false;

    prepared = false;
    // This board inherits firmware's device mappings. PL011 is outside
    // RAM and outside all UEFI descriptors, including runtime devices.
    // Reject any contrary owner before authorizing even a diagnostic.
    if (!board.uart.base || board.uart.base % PAGE || board.uart.bytes != PAGE
        || board.uart.base > UINT64_MAX - PAGE) return false;
    for (unsigned i = 0; i < sizeof board.memory.banks / sizeof *board.memory.banks; ++i)
        if (uart_conflict(board.memory.banks[i])) return false;
    for (unsigned i = 0; i < sizeof board.memory.devices / sizeof *board.memory.devices; ++i)
        if (uart_conflict(board.memory.devices[i])) return false;
    size_t count = map_count(boot);
    if (!count) return false;
    for (size_t i = 0; i < count; ++i) {
        struct span s;
        enum backing owner;
        if (!map_extent(boot, i, &s, &owner) || uart_conflict(s)) return false;
    }
    prepared = true;
    return true;
}

const struct virt_resources *virt_board(void) {
    return prepared ? &board : NULL;
}
