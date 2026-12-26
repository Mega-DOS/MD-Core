// hal/tests/test_tree.c  |  Exercise the ArmVirt board's device-tree boundary.
//
// Synthetic firmware descriptions use the flattened device-tree wire format.
// See ../../boot/docs/README.md for the ArmVirt serial checkpoint.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../virt/tree.h"

enum { HEADER = 40, MEMRESERVE = 48, STRUCTURE = 128 };

struct fixture {
    uint8_t blob[4096], strings[512];
    size_t next, names;
};

static void big32(uint8_t *p, uint32_t word) {
    for (unsigned i = 0; i < 4; ++i) p[i] = word >> (24 - 8 * i);
}

static void word(struct fixture *f, uint32_t value) {
    assert(f->next + 4 < sizeof f->blob);
    big32(f->blob + f->next, value);
    f->next += 4;
}

static void bytes(struct fixture *f, const void *data, size_t size) {
    assert(f->next + size + 3 < sizeof f->blob);
    if (size) memcpy(f->blob + f->next, data, size);
    f->next = (f->next + size + 3) & ~(size_t)3;
}

static void node(struct fixture *f, const char *name) {
    word(f, 1);
    bytes(f, name, strlen(name) + 1);
}

static void end(struct fixture *f) {
    word(f, 2);
}

static void property(struct fixture *f, const char *name, const void *data, size_t size) {
    size_t name_bytes = strlen(name) + 1;
    assert(f->names + name_bytes <= sizeof f->strings);
    memcpy(f->strings + f->names, name, name_bytes);
    word(f, 3);
    word(f, size);
    word(f, f->names);
    f->names += name_bytes;
    bytes(f, data, size);
}

static void string(struct fixture *f, const char *name, const char *value) {
    property(f, name, value, strlen(value) + 1);
}

static void cells(struct fixture *f, const char *name, const uint32_t *values, size_t count) {
    uint8_t data[64];
    assert(count <= sizeof data / 4);
    for (size_t i = 0; i < count; ++i) big32(data + 4 * i, values[i]);
    property(f, name, data, count * 4);
}
#define CELLS(f, name, ...) cells((f), (name), (const uint32_t[]){__VA_ARGS__}, \
                                 sizeof((const uint32_t[]){__VA_ARGS__}) / 4)

static size_t finish(struct fixture *f) {
    end(f);
    word(f, 9);
    size_t total = f->next + f->names;
    assert(total <= sizeof f->blob);
    memcpy(f->blob + f->next, f->strings, f->names);
    uint32_t header[] = {0xd00dfeed, total, STRUCTURE, f->next, MEMRESERVE,
                         17, 16, 0, f->names, f->next - STRUCTURE};
    for (size_t i = 0; i < sizeof header / sizeof *header; ++i)
        big32(f->blob + 4 * i, header[i]);
    return total;
}

static void moved_console_and_memory(void) {
    struct fixture f = {.next = STRUCTURE};
    node(&f, "");
    CELLS(&f, "#address-cells", 2);
    CELLS(&f, "#size-cells", 1);
    node(&f, "chosen");
    string(&f, "stdout-path", "/serial@131000000:115200n8");
    end(&f);
    node(&f, "memory@ac000000");
    string(&f, "device_type", "memory");
    CELLS(&f, "reg", 0, 0xac000000, 0x08000000);
    end(&f);
    node(&f, "serial@131000000");
    const char compatible[] = "arm,primecell\0arm,pl011";
    property(&f, "compatible", compatible, sizeof compatible);
    CELLS(&f, "reg", 1, 0x31000000, 0x1000);
    end(&f);
    size_t length = finish(&f);
    struct virt_resources resources;
    assert(virt_tree(f.blob, length, &resources));
    assert(resources.memory.banks[0].base == 0xac000000);
    assert(resources.memory.banks[0].bytes == 0x08000000);
    assert(!resources.memory.banks[1].bytes);
    assert(resources.uart.base == 0x131000000ULL && resources.uart.bytes == 0x1000);
}


enum translated_case {
    TRANSLATED, ADJACENT_BANKS, DISABLED_CONSOLE, DISABLED_BUS, MISSING_RANGES, PARTIAL_RANGE,
    AMBIGUOUS_RANGE, OVERFLOW_RANGE, OVERLAP_UART, INVALID_COMPATIBLE, MISSING_ALIAS,
    DUPLICATE_NODE, DUPLICATE_PROPERTY, MALFORMED_STATUS, OUTSIDE_RESERVE,
    DYNAMIC_RESERVE, BAD_CELLS, BAD_REG, BAD_RESERVE_STATUS,
    OVERLAP_SIBLING_REG, OVERLAP_ROOT_REG, OVERLAP_PCI_RANGE, OVERLAP_BUS_RANGE
};

static size_t translated_fixture(struct fixture *f, enum translated_case variant) {
    // A firmware reservation crosses a page boundary and overlaps the
    // first page reserved by the static reserved-memory node.
    big32(f->blob + MEMRESERVE + 4, 0x84000fff);
    big32(f->blob + MEMRESERVE + 12, 2);
    node(f, "");
    CELLS(f, "#address-cells", 2);
    CELLS(f, "#size-cells", 2);
    node(f, variant == ADJACENT_BANKS ? "memory@88000000" : "memory@ae000000");
    string(f, "device_type", "memory");
    CELLS(f, "reg", 0, variant == ADJACENT_BANKS ? 0x88000000 : 0xae000000,
          0, 0x04000000, 0, 0x84000000, 0, 0x04000000);
    end(f);
    node(f, "memory@60000000");
    string(f, "device_type", "memory");
    if (variant == MALFORMED_STATUS)
        property(f, "status", "okay\0off", sizeof "okay\0off");
    else
        string(f, "status", "disabled");
    CELLS(f, "reg", 0, 0x60000000, 0, 0x01000000);
    end(f);
    node(f, "chosen");
    word(f, 4);
    string(f, "stdout-path", "serial5:115200n8");
    if (variant == DUPLICATE_PROPERTY)
        string(f, "stdout-path", "/fabric@0/bridge/uart@12000");
    end(f);
    node(f, "fabric@0");
    CELLS(f, "#address-cells", variant == BAD_CELLS ? 3 : 1);
    CELLS(f, "#size-cells", 1);
    if (variant == DISABLED_BUS) string(f, "status", "disabled");
    if (variant == PARTIAL_RANGE)
        CELLS(f, "ranges", 0x10000, 1, 0x71000000, 0x2800);
    else if (variant == AMBIGUOUS_RANGE)
        CELLS(f, "ranges", 0x10000, 1, 0x71000000, 0x10000, 0x12000, 1, 0x81000000, 0x1000);
    else if (variant == OVERFLOW_RANGE)
        CELLS(f, "ranges", 0x10000, UINT32_MAX, 0xfffff000, 0x10000);
    else if (variant == OVERLAP_UART)
        CELLS(f, "ranges", 0x10000, 0, 0x84000000, 0x10000);
    else if (variant != MISSING_RANGES)
        CELLS(f, "ranges", 0x10000, 1, 0x71000000, 0x10000);
    node(f, "bridge");
    CELLS(f, "#address-cells", 1);
    CELLS(f, "#size-cells", 1);
    property(f, "ranges", NULL, 0);
    node(f, "uart@12000");
    if (variant == DISABLED_CONSOLE) string(f, "status", "disabled");
    if (variant == INVALID_COMPATIBLE)
        string(f, "compatible", "arm,pl011-extra");
    else
        string(f, "compatible", "arm,pl011");
    if (variant == BAD_REG)
        CELLS(f, "reg", 0x12000);
    else
        CELLS(f, "reg", 0x12000, 0x1000);
    end(f);
    if (variant == OVERLAP_SIBLING_REG) {
        node(f, "timer@12400");
        CELLS(f, "reg", 0x12400, 0x400);
        end(f);
    }
    if (variant == DUPLICATE_NODE) {
        node(f, "uart@12000");
        end(f);
    }
    end(f);
    end(f);
    if (variant == OVERLAP_ROOT_REG) {
        node(f, "smmuv3@171000000");
        string(f, "compatible", "arm,smmu-v3");
        CELLS(f, "reg", 1, 0x71000000, 0, 0x10000);
        end(f);
    }
    if (variant == OVERLAP_PCI_RANGE) {
        node(f, "pcie@31000000");
        string(f, "device_type", "pci");
        CELLS(f, "#address-cells", 3);
        CELLS(f, "#size-cells", 2);
        CELLS(f, "reg", 0, 0x31000000, 0, 0x100000);
        CELLS(f, "ranges", 0x02000000, 0, 0x10000000, 1, 0x71000000, 0, 0x10000);
        end(f);
    }
    if (variant == OVERLAP_BUS_RANGE) {
        node(f, "platform-bus@171000000");
        CELLS(f, "#address-cells", 1);
        CELLS(f, "#size-cells", 1);
        CELLS(f, "ranges", 0, 1, 0x71000000, 0x10000);
        end(f);
    }
    node(f, "aliases");
    if (variant != MISSING_ALIAS) string(f, "serial5", "/fabric@0/bridge/uart@12000");
    end(f);
    node(f, "reserved-memory");
    CELLS(f, "#address-cells", 2);
    CELLS(f, "#size-cells", 2);
    property(f, "ranges", NULL, 0);
    node(f, "boot-data@84001800");
    if (variant == BAD_RESERVE_STATUS) string(f, "status", "enabeld");
    if (variant == DYNAMIC_RESERVE)
        CELLS(f, "size", 0, 0x2000);
    else
        CELLS(f, "reg", 0, variant == OUTSIDE_RESERVE ? 0x73001800 : 0x84001800, 0, 0x1900);
    property(f, "no-map", NULL, 0);
    end(f);
    node(f, "disabled@ae001000");
    string(f, "status", "disabled");
    CELLS(f, "reg", 0, 0xae001000, 0, 0x2000);
    end(f);
    end(f);
    node(f, "flash@3000000");
    string(f, "compatible", "cfi-flash");
    string(f, "status", "disabled");
    CELLS(f, "reg", 0, 0x03000000, 0, 0x02000000, 0, 0x06000000, 0, 0x02000000);
    end(f);
    node(f, "rtc@9500000");
    string(f, "compatible", "arm,pl031");
    string(f, "status", "disabled");
    CELLS(f, "reg", 0, 0x09500000, 0, 0x1000);
    end(f);
    return finish(f);
}

static void translated_alias_and_reservations(void) {
    struct fixture f = {.next = STRUCTURE};
    size_t length = translated_fixture(&f, TRANSLATED);
    struct virt_resources resources;
    assert(virt_tree(f.blob, length, &resources));
    assert(resources.memory.banks[0].base == 0x84000000);
    assert(resources.memory.banks[1].base == 0xae000000);
    assert(resources.memory.banks[0].bytes == 0x04000000 && resources.memory.banks[1].bytes == 0x04000000);
    assert(!resources.memory.banks[2].bytes);
    assert(resources.uart.base == 0x171002000ULL && resources.uart.bytes == 0x1000);
    assert(resources.memory.reserved[0].base == 0x84000000);
    assert(resources.memory.reserved[0].bytes == 0x4000);
    assert(!resources.memory.reserved[1].bytes);
    assert(resources.memory.devices[0].base == 0x03000000 && resources.memory.devices[0].bytes == 0x02000000);
    assert(resources.memory.devices[1].base == 0x06000000 && resources.memory.devices[1].bytes == 0x02000000);
    assert(resources.memory.devices[2].base == 0x09500000 && resources.memory.devices[2].bytes == 0x1000);
    assert(!resources.memory.devices[3].bytes);
}

static void adjacent_ram_banks(void) {
    struct fixture f = {.next = STRUCTURE};
    size_t length = translated_fixture(&f, ADJACENT_BANKS);
    struct virt_resources resources;
    assert(virt_tree(f.blob, length, &resources));
    assert(resources.memory.banks[0].base == 0x84000000);
    assert(resources.memory.banks[0].bytes == 0x08000000);
    assert(!resources.memory.banks[1].bytes);
}

static void unsafe_bindings(void) {
    for (enum translated_case variant = DISABLED_CONSOLE; variant <= OVERLAP_BUS_RANGE; ++variant) {
        struct fixture f = {.next = STRUCTURE};
        size_t length = translated_fixture(&f, variant);
        struct virt_resources resources;
        assert(!virt_tree(f.blob, length, &resources));
        assert(!resources.uart.bytes);
    }
}

static void invalid_blob(void) {
    struct fixture f = {.next = STRUCTURE};
    size_t length = translated_fixture(&f, TRANSLATED);
    struct virt_resources resources;
    for (size_t bytes = 0; bytes < length; ++bytes)
        assert(!virt_tree(f.blob, bytes, &resources));

    big32(f.blob + 20, 16);  // Old version lacks the structure length.
    assert(!virt_tree(f.blob, length, &resources));
    big32(f.blob + 20, 17);
    big32(f.blob + 24, 18);  // Minimum reader version cannot exceed producer.
    assert(!virt_tree(f.blob, length, &resources));
    big32(f.blob + 24, 16);
    big32(f.blob + 32, UINT32_MAX);
    assert(!virt_tree(f.blob, length, &resources));
    big32(f.blob + 32, f.names);
    big32(f.blob + 36, f.next - STRUCTURE - 4);  // Missing FDT_END.
    assert(!virt_tree(f.blob, length, &resources));
    big32(f.blob + 36, f.next - STRUCTURE);
    big32(f.blob + STRUCTURE + 12, UINT32_MAX);  // First property's value length.
    assert(!virt_tree(f.blob, length, &resources));
    big32(f.blob + STRUCTURE + 12, 4);
    big32(f.blob + STRUCTURE + 16, f.names);  // First property's string offset.
    assert(!virt_tree(f.blob, length, &resources));
    big32(f.blob + STRUCTURE + 16, 0);
    f.blob[length - 1] = 'x';  // Unterminated property-name table.
    assert(!virt_tree(f.blob, length, &resources));
}

static void captured_virt(const char *name) {
    FILE *file = fopen(name, "rb");
    assert(file && !fseek(file, 0, SEEK_END));
    long size = ftell(file);
    assert(size > 0 && !fseek(file, 0, SEEK_SET));
    uint8_t *blob = malloc(size);
    assert(blob && fread(blob, 1, size, file) == (size_t)size && !fclose(file));
    struct virt_resources resources;
    assert(virt_tree(blob, size, &resources));
    assert(resources.memory.banks[0].base == 0x40000000);
    assert(resources.memory.banks[0].bytes == 128 * 1024 * 1024);
    assert(!resources.memory.banks[1].bytes);
    assert(resources.uart.base == 0x09000000 && resources.uart.bytes == 0x1000);
    assert(resources.memory.devices[0].base == 0 && resources.memory.devices[0].bytes == 0x04000000);
    assert(resources.memory.devices[1].base == 0x04000000 && resources.memory.devices[1].bytes == 0x04000000);
    assert(resources.memory.devices[2].base == 0x09010000 && resources.memory.devices[2].bytes == 0x1000);
    free(blob);
}

int main(int argc, char **argv) {
    moved_console_and_memory();
    translated_alias_and_reservations();
    unsafe_bindings();
    adjacent_ram_banks();
    invalid_blob();
    for (int i = 1; i < argc; ++i) captured_virt(argv[i]);
}
