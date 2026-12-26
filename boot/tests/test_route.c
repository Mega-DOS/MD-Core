// boot/tests/test_route.c | Exercise the bounded firmware route parser.
//
// Fixtures describe the Q35 root, one assigned endpoint, its namespace,
// GPT partition and complete device-path terminator. See boot/docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "../../hal/q35/route.h"
#include "../../monitor/disk.h"

// Q35 MAP output for the default UTM disk, from Device path through End.
static const uint8_t fixture[] = {
    0x02,0x01,0x0c,0x00,0xd0,0x41,0x03,0x0a,0x00,0x00,0x00,0x00,0x01,0x01,0x06,0x00,
    0x00,0x01,0x03,0x17,0x10,0x00,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x04,0x01,0x2a,0x00,0x01,0x00,0x00,0x00,0x00,0x08,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x02,0x00,0x00,0x00,0x00,0x00,0xe0,0xac,0x1f,0x62,0x82,0xe9,
    0xfa,0x46,0x86,0x95,0x06,0xb3,0x2c,0x27,0x8c,0x5d,0x02,0x02,0x7f,0xff,0x04,0x00,
};

static struct handoff handoff;

static void setup(void) {
    __builtin_memset(&handoff, 0, sizeof handoff);
    __builtin_memcpy(handoff.device, fixture, sizeof fixture);
    handoff.device_bytes = sizeof fixture;
}

static int valid_moved_endpoint(void) {
    setup();
    handoff.device[17] = 3;
    struct boot_route route;
    return q35_boot_route(&handoff, 24, &route) && !q35_boot_route(&handoff, 280, &route)
        && route.device == 3 && route.function == 0 && route.nsid == 1
        && route.partition_number == 1;
}

static int rejects_invalid_pci_function(void) {
    setup();
    handoff.device[16] = 1;
    struct boot_route route;
    return !q35_boot_route(&handoff, 8, &route);
}

static int rejects_wrapped_partition(void) {
    setup();
    for (unsigned i = 0; i < 8; ++i) handoff.device[42 + i] = 0xff;
    struct boot_route route;
    return !q35_boot_route(&handoff, 8, &route);
}

static int rejects_bad_paths(void) {
    struct boot_route route;
    setup();
    for (unsigned i = 0; i < sizeof fixture; ++i) {
        handoff.device_bytes = i;
        if (q35_boot_route(&handoff, 8, &route)) return 0;
    }
    handoff.device_bytes = sizeof fixture + 4; // Second instance after End Entire.
    if (q35_boot_route(&handoff, 8, &route)) return 0;
    handoff.device_bytes = sizeof handoff.device + 1;
    if (q35_boot_route(&handoff, 8, &route)) return 0;
    // Unknown root UID, oversized PCI node, bridge hop, non-GPT signature,
    // End Instance and a short End Entire all fail before granting access.
    static const uint8_t offsets[] = {8, 15, 18, 75, 77, 78};
    for (unsigned i = 0; i < sizeof offsets; ++i) {
        setup();
        handoff.device[offsets[i]] = 1;
        if (q35_boot_route(&handoff, 8, &route)) return 0;
    }
    return 1;
}

static void put64(uint8_t *p, uint64_t value) {
    for (unsigned i = 0; i < 8; ++i) p[i] = (uint8_t)(value >> (i * 8));
}

static int rejects_wrong_requester(void) {
    setup();
    struct nvme_report report = {0};
    report.mode = NVME_READ_BLOCK;
    report.lba = 1;
    report.blocks = 135168;
    report.block_bytes = 512;
    report.nsid = 1;
    __builtin_memcpy(report.serial, "MD0001              ", 20);
    __builtin_memcpy(report.header, "EFI PART", 8);
    put64(report.header + 24, 1);
    put64(report.header + 32, report.blocks - 1);
    put64(report.header + 72, 2);
    put64(report.header + 80, 0x8000000080ULL);
    static const uint8_t efi_type[16] = {
        0x28,0x73,0x2a,0xc1,0x1f,0xf8,0xd2,0x11,0xba,0x4b,0,0xa0,0xc9,0x3e,0xc9,0x3b
    };
    __builtin_memcpy(report.entries, efi_type, sizeof efi_type);
    __builtin_memcpy(report.entries + 16, fixture + 58, 16);
    put64(report.entries + 32, 2048);
    put64(report.entries + 40, 133119);
    return boot_match(&handoff, &report, "MD0001", 1, 8)
        && !boot_match(&handoff, &report, "MD0001", 1, 9);
}

int main(void) {
    return valid_moved_endpoint() && rejects_invalid_pci_function()
        && rejects_wrapped_partition() && rejects_bad_paths()
        && rejects_wrong_requester() ? 0 : 1;
}
