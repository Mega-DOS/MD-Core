// hal/tests/test_discovery.c  |  Supply firmware records for a third Q35 placement.
//
// Model low physical addresses as offsets into a host array. The handoff
// itself is separate, as for the ledger tests. See ../docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../q35/discovery.h"

static struct handoff boot;
static struct machine machine;
static uint8_t ram[0x5000];
enum { ROOT = 0x1014, DIRECTORY = 0x2000, CONFIG = 0x3000 };
static const uint64_t window = 0xd0000000;

static void put(unsigned at, uint64_t value, unsigned bytes) {
    memcpy(ram + at, &value, bytes);
}

static void seal(unsigned start, unsigned bytes, unsigned field) {
    uint8_t sum = 0;
    for (unsigned i = 0; i < bytes; i++) sum += ram[start + i];
    ram[start + field] -= sum;
}

static void fixture(void) {
    memset(ram, 0, sizeof ram);
    memcpy(ram + ROOT, "RSD PTR ", 8);
    ram[ROOT + 15] = 2;
    put(ROOT + 20, 36, 4);
    put(ROOT + 24, DIRECTORY, 8);
    seal(ROOT, 20, 8);
    seal(ROOT, 36, 32);
    memcpy(ram + DIRECTORY, "XSDT", 4);
    put(DIRECTORY + 4, 44, 4);
    ram[DIRECTORY + 8] = 1;
    put(DIRECTORY + 36, CONFIG, 8);
    seal(DIRECTORY, 44, 9);
    memcpy(ram + CONFIG, "MCFG", 4);
    put(CONFIG + 4, 60, 4);
    ram[CONFIG + 8] = 1;
    put(CONFIG + 44, window, 8);
    ram[CONFIG + 55] = 255;
    seal(CONFIG, 60, 9);
    struct region map[] = {
        {.type=0, .base=0, .pages=1},
        {.type=9, .base=PAGE, .pages=4},
        {.type=7, .base=5*PAGE, .pages=155},
        {.type=1, .base=0x100000, .pages=16},
        {.type=7, .base=0x110000, .pages=32496},
        {.type=0, .base=window, .pages=65536},
        {.type=11, .base=0xffc00000, .pages=1024}
    };
    boot = (struct handoff){.image=0x100000, .image_bytes=16*PAGE, .platform_table=ROOT,
        .stride=sizeof *map, .map_version=1, .map_bytes=sizeof map};
    memcpy(boot.map, map, sizeof map);
}

static const char *discover(uint64_t bytes, uint64_t decoder) {
    return q35_memory(&boot, boot.image, bytes, decoder, (uintptr_t)ram, &machine);
}

int main(void) {
    fixture();
    assert(!discover(RAM_BYTES, window | 1));
    assert(machine.ecam.base == window && machine.ecam.bytes == 0x10000000);
    // Keep the checked DMAR extent until bus enumeration can match it.
    // Absence is distinct from a malformed directory or two descriptions.
    assert(!machine.acpi.dmar.bytes);
    put(DIRECTORY + 4, 52, 4);
    put(DIRECTORY + 44, 0x4000, 8);
    seal(DIRECTORY, 52, 9);
    memcpy(ram + 0x4000, "DMAR", 4);
    put(0x4004, 64, 4);
    ram[0x4008] = 1;
    seal(0x4000, 64, 9);
    assert(!discover(RAM_BYTES, window | 1));
    assert(machine.acpi.dmar.base == 0x4000 && machine.acpi.dmar.bytes == 64);
    memcpy(ram + 0x4100, ram + 0x4000, 64);
    put(DIRECTORY + 4, 60, 4);
    put(DIRECTORY + 52, 0x4100, 8);
    seal(DIRECTORY, 60, 9);
    assert(discover(RAM_BYTES, window | 1));
    memcpy(ram + 0x4100, "APIC", 4);
    seal(0x4100, 64, 9);
    assert(!discover(RAM_BYTES, window | 1));
    assert(machine.acpi.madt.base == 0x4100 && machine.acpi.madt.bytes == 64);
    memcpy(ram + 0x4000, "APIC", 4);
    seal(0x4000, 64, 9);
    assert(discover(RAM_BYTES, window | 1));
    memcpy(ram + 0x4000, "FACP", 4);
    memcpy(ram + 0x4100, "SPCR", 4);
    seal(0x4000, 64, 9);
    seal(0x4100, 64, 9);
    assert(!discover(RAM_BYTES, window | 1));
    assert(machine.acpi.fadt.base == 0x4000 && machine.acpi.spcr.base == 0x4100);
    memcpy(ram + 0x4100, "FACP", 4);
    seal(0x4100, 64, 9);
    assert(discover(RAM_BYTES, window | 1));
    memcpy(ram + 0x4000, "SPCR", 4);
    memcpy(ram + 0x4100, "SPCR", 4);
    seal(0x4000, 64, 9);
    seal(0x4100, 64, 9);
    assert(discover(RAM_BYTES, window | 1));
    memcpy(ram + 0x4100, "DBG2", 4);
    seal(0x4100, 64, 9);
    assert(discover(RAM_BYTES, window | 1));
    fixture();
    assert(!discover(RAM_BYTES, window | 1) && !machine.acpi.dmar.bytes);
    assert(!machine.acpi.fadt.bytes && !machine.acpi.spcr.bytes);
    assert(!outside_ecam(machine.ecam, window - PAGE, 4 * PAGE));
    assert(!outside_ecam(machine.ecam, window, 4 * PAGE));
    assert(outside_ecam(machine.ecam, window - 4 * PAGE, 4 * PAGE));
    assert(outside_ecam(machine.ecam, window + 0x10000000, 4 * PAGE));
    assert(machine.memory.total == 32768 && machine.memory.image == 16);
    assert(discover(RAM_BYTES, window));
    assert(discover(RAM_BYTES, window | 3));
    assert(discover(RAM_BYTES, window | 0x1001));
    assert(discover(RAM_BYTES, (1ULL << 32) | window | 1));
    assert(discover(RAM_BYTES - PAGE, window | 1));
    assert(discover(RAM_BYTES, 0xf0000001));
    boot.map_bytes -= boot.stride;
    assert(discover(RAM_BYTES, window | 1));
    fixture();
    struct region partial = {.type=0, .base=window, .pages=65535};
    memcpy(boot.map + 5 * boot.stride, &partial, sizeof partial);
    assert(discover(RAM_BYTES, window | 1));
    partial.type = 11;
    partial.pages++;
    memcpy(boot.map + 5 * boot.stride, &partial, sizeof partial);
    assert(discover(RAM_BYTES, window | 1));
    fixture();
    machine.ecam.base = 0;
    machine.memory.total = 0;
    boot.platform_table = UINT64_MAX - 15;
    assert(discover(RAM_BYTES, window | 1));
    boot.platform_table = RAM_BYTES - 16;
    assert(discover(RAM_BYTES, window | 1));
    boot.platform_table = 0x5000;
    assert(discover(RAM_BYTES, window | 1));
    for (unsigned at = 0; at < 36; ++at) {
        fixture();
        ram[ROOT + at] ^= 1;
        assert(discover(RAM_BYTES, window | 1));
    }
    fixture();
    put(ROOT + 24, 0x4ff0, 8);
    seal(ROOT, 36, 32);
    assert(discover(RAM_BYTES, window | 1));
    fixture();
    put(DIRECTORY + 36, UINT64_MAX, 8);
    seal(DIRECTORY, 44, 9);
    assert(discover(RAM_BYTES, window | 1));
    fixture();
    put(DIRECTORY + 4, 52, 4);
    put(DIRECTORY + 44, CONFIG, 8);
    seal(DIRECTORY, 52, 9);
    assert(discover(RAM_BYTES, window | 1));
    fixture();
    ram[DIRECTORY + 9]++;
    assert(discover(RAM_BYTES, window | 1));
    fixture();
    ram[CONFIG + 9]++;
    assert(discover(RAM_BYTES, window | 1));
    for (unsigned at = 36; at < 60; ++at) {
        fixture();
        ram[CONFIG + at] ^= 1;
        seal(CONFIG, 60, 9);
        assert(discover(RAM_BYTES, window | 1));
    }
    fixture();
    put(CONFIG + 4, UINT32_MAX, 4);
    assert(discover(RAM_BYTES, window | 1));
    assert(!machine.ecam.base && !machine.memory.total);
    fixture();
    ram[DIRECTORY + 8] = 0;
    seal(DIRECTORY, 44, 9);
    assert(discover(RAM_BYTES, window | 1));
    fixture();
    ram[ROOT + 15] = 3;
    seal(ROOT, 20, 8);
    seal(ROOT, 36, 32);
    assert(discover(RAM_BYTES, window | 1));
    fixture();
    ram[ROOT + 35] = 1;
    seal(ROOT, 36, 32);
    assert(discover(RAM_BYTES, window | 1));
    puts("Q35 discovery passed");
}
