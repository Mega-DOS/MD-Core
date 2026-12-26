// hal/virt/start.c  |  Stop at the first native ArmVirt serial checkpoint.
//
// The single image keeps the firmware translations and all reservations.
// PL011 polling follows the MD-Design UEFI probe. See ../../boot/docs/README.md.
//
// Copyright (c) 2026 Mega-DOS contributors. Co-authored with OpenAI Codex.
// MIT, see LICENSE.

#include "../../microkernel/memory.h"
#include "cpu.h"
#include "firmware.h"
#include "pl011.h"

static volatile uint32_t *console;

static void put(char c) {
    if (!pl011_put(console, (uint8_t)c)) cpu_halt();
}

static void line(const char *s) {
    while (*s) put(*s++);
}

static void number(uint64_t value, unsigned base) {
    char digits[20];
    unsigned n = 0;
    do {
        digits[n++] = "0123456789ABCDEF"[value % base];
        value /= base;
    } while (value);
    while (n) put(digits[--n]);
}

static void decimal(uint64_t value) { number(value, 10); }

static bool same(const uint8_t *a, const void *expected, unsigned count) {
    const uint8_t *b = expected;
    for (unsigned i = 0; i < count; ++i)
        if (a[i] != b[i]) return false;
    return true;
}

static bool matches_boot_source(const struct handoff *boot) {
    // This is a trusted test fixture, not a signature check. Match the
    // actual loaded file, NVMe namespace and ESP to tools/disk.py.
    static const uint16_t file[] = u"\\EFI\\BOOT\\BOOTAA64.EFI";
    static const uint8_t disk[] = {
        0x3b,0xa0,0x0c,0x22,0x51,0xe1,0xab,0x46,0x9a,0x6b,0x9a,0x2f,0x75,0x2d,0x2d,0x99
    };
    static const uint8_t esp[] = {
        0xe0,0xac,0x1f,0x62,0x82,0xe9,0xfa,0x46,0x86,0x95,0x06,0xb3,0x2c,0x27,0x8c,0x5d
    };
    // The file node adds a four-byte header and a four-byte end node
    // to the UTF-16 path including its terminator.
    if (boot->platform_table || boot->disk_blocks != 135168
        || !same(boot->disk_guid, disk, sizeof disk)
        || boot->file_bytes != sizeof file + 8 || boot->file[0] != 4 || boot->file[1] != 4
        || boot->file[2] != sizeof file + 4 || boot->file[3]
        || !same(boot->file + 4, file, sizeof file)
        || !same(boot->file + 4 + sizeof file, "\x7f\xff\x04\0", 4)
        || boot->device_bytes > sizeof boot->device || boot->device_bytes < 62) return false;
    // The final 46 bytes are a GPT hard drive node and end node.
    // The preceding 16-byte messaging node must name NVMe namespace 1.
    // In the hard drive node the 16-byte partition signature begins at
    // byte 24. Bytes 40 and 41 select GPT and a GUID signature.
    const uint8_t *hd = boot->device + boot->device_bytes - 46;
    return same(hd - 16, "\x03\x17\x10\0\x01\0\0\0", 8)
        && same(hd, "\x04\x01\x2a\0\x01\0\0\0", 8) && same(hd + 24, esp, sizeof esp)
        && same(hd + 40, "\x02\x02\x7f\xff\x04\0", 6);
}

[[noreturn]] void kernel_entry(const struct handoff *boot, size_t bytes) {
    // The native stub switched stacks and masked interrupts. Sample this
    // C frame before reporting success. No UEFI calls or device takeover.
    uintptr_t sp = cpu_stack(), bottom = (uintptr_t)bootstrap.data;
    const struct virt_resources *board = virt_board();
    if (!board || !boot || bytes != sizeof *boot || sp % 16
        || sp < bottom || sp >= bottom + sizeof bootstrap.data) cpu_halt();
    // The loader proved this console independently of the handoff version.
    // No address from a rejected record is ever used as a device pointer.
    if (!cpu_device_page(board->uart.base)) cpu_halt();
    console = (volatile uint32_t *)board->uart.base;
    struct ledger sum;
    if (boot->magic != STAGE0 || boot->version != HANDOFF_VERSION
        || boot->length != bytes || boot->armed || !matches_boot_source(boot)
        || !memory_account(boot, (uintptr_t)boot, &board->memory, &sum)) {
        line("\r\nMD-CORE ARM HANDOFF REFUSED\r\n");
        cpu_halt();
    }
    line("\r\nUEFI revision "); decimal(boot->uefi_revision);
    line(" firmware "); decimal(boot->firmware_revision);
    line("\r\nNative EL"); decimal(cpu_level());
    line("  stack used "); decimal(bottom + sizeof bootstrap.data - sp);
    line("\r\nMD-CORE AArch64 virt-10.0 DT PL011 base "); number(board->uart.base, 16);
    line(" bytes "); decimal(board->uart.bytes); line("\r\n");
    line("Boot NVMe GPT EFI/BOOT/BOOTAA64.EFI\r\n");
    line("RAM base "); number(board->memory.banks[0].base, 16);
    line(" pages "); decimal(sum.total);
    line(" conventional "); decimal(sum.free);
    line(" image "); decimal(sum.image);
    line(" retained "); decimal(sum.retained);
    line("\r\nMD-CORE ARM POST-UEFI OK\r\n");
    cpu_halt();
}
