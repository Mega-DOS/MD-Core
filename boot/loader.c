// boot/loader.c  |  Build the last record the kernel will receive from firmware.
//
// UEFI starts efi_main on its own stack. We can ask about the boot disk
// until ExitBootServices succeeds. The selected CPU supplies the terminal
// halt and stack entry. See docs/README.md for the call path.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "stage0.h"
#include "cpu.h"
#include "firmware.h"

// Firmware owns these binary layouts. Skip unused fields without moving
// the ones we need. Each uint64_t placeholder consumes one 64-bit slot.
// GUIDs are 16-byte identifiers. Two little-endian halves make it easy
// to compare their in-memory bytes without formatting a string.
struct guid { uint64_t lo, hi; };
struct config { struct guid id; uint64_t table; };
struct system_table {
    uint64_t signature;
    uint32_t revision, header_size;
    uint64_t checksum, vendor;
    uint32_t firmware_revision, padding;
    uint64_t reserved[6], runtime, boot, count;
    struct config *tables;
};
struct loaded_image {
    uint64_t header[3];
    void *device;
    const uint8_t *file;
    uint64_t reserved[3], base, bytes;
};
static_assert(offsetof(struct loaded_image, base) == 64);
static_assert(offsetof(struct system_table, boot) == 96);

// The selected EFI stubs read these globals. Only the copied info
// record and the new stack are inputs to the kernel. A firmware handle or
// service pointer would have no useful lifetime in the command loop.
uint64_t boot_services, runtime_services;
static struct handoff info;
struct stack bootstrap;

// EFI_BLOCK_IO_MEDIA has five one-byte flags after MediaId. Padding
// aligns BlockSize at 12, IoAlign at 16 and the 64-bit LastBlock at 24.
struct media {
    uint32_t id;
    uint8_t removable, present, partition, read_only, caching;
    uint32_t size, alignment;
    uint64_t last_block;
};
static_assert(offsetof(struct media, last_block) == 24);
struct block_io { uint64_t revision; struct media *media; };

// These look like ordinary C functions. The linker resolves each name to
// a short piece of assembly in efi.S that dispatches one UEFI operation.
// For EFI_STATUS, zero is success. This loader rejects other results
// except where it explicitly handles an optional field or a retry.
uint64_t firmware_locate(const struct guid *, uint8_t **, void **);
uint64_t firmware_locate_protocol(const struct guid *, void *, void **);
uint64_t firmware_read(struct block_io *, uint32_t, uint64_t, size_t, void *);
uint64_t firmware_protocol(void *, const struct guid *, void **);
uint64_t firmware_variable(const uint16_t *, const struct guid *, uint32_t *, uint64_t *, void *);
uint64_t firmware_map(uint64_t *, void *, uint64_t *, uint64_t *, uint32_t *);
uint64_t firmware_exit(void *, uint64_t);
[[noreturn]] void enter(const struct handoff *, size_t, void *);

// A UEFI device path is a chain of variable-sized records. Each begins
// with type, subtype and a little-endian length INCLUDING that header.
// Firmware supplies a readable path. Bound the copy and require an end node
// so the monitor never has to follow a pointer back into firmware memory.
static uint32_t copy_path(uint8_t *dest, const uint8_t *path) {
    if (!path) return 0;
    for (unsigned i = 0; i <= sizeof info.device - 4;) {
        unsigned size = path[i+2] | (path[i+3] << 8);
        if (size < 4 || size > sizeof info.device - i) return 0;
        bool end = path[i] == 0x7f && path[i+1] == 0xff;
        for (unsigned j = 0; j < size; ++j, ++i) dest[i] = path[i];
        if (end) return i;
    }
    return 0;
}

static bool disk_source(void) {
    // Resolve the parent of the final GPT partition node. Only record the
    // source of the trusted fixture. No identity check for native writes.
    static const struct guid block = {0x11d26459964e5b21, 0x3b7269c9a000398e};
    alignas(PAGE) static uint8_t sector[512];
    // Our ESP path ends with a 42-byte hard-drive node followed by a
    // four-byte end node. The last two fields select GPT and a GUID.
    uint8_t *cursor = info.device;
    if (info.device_bytes < 46) return false;
    uint8_t *partition = cursor + info.device_bytes - 46;
    if (partition[0] != 4 || partition[1] != 1 || partition[2] != 42
        || partition[3] || partition[40] != 2 || partition[41] != 2) return false;
    // Temporarily terminate our private copy just before the partition.
    // Otherwise LocateDevicePath can return the partition's Block I/O
    // handle and LBA 1 would mean the second sector INSIDE the filesystem.
    uint8_t saved[4];
    __builtin_memcpy(saved, partition, 4);
    __builtin_memcpy(partition, "\x7f\xff\x04\x00", 4);
    void *disk, *interface;
    uint64_t status = firmware_locate(&block, &cursor, &disk);
    __builtin_memcpy(partition, saved, 4);
    if (status || cursor != partition || firmware_protocol(disk, &block, &interface))
        return false;
    // Read logical block 1 of the whole disk through firmware. The 512-byte
    // sector size is a constraint of this test disk. The native driver
    // later reads the GPT independently. Retain the original header
    // and the device capacity even when the firmware path has no EUI.
    struct block_io *io = interface;
    if (!io || !io->media || !io->media->present || io->media->last_block == UINT64_MAX
        || io->media->last_block < 2 || io->media->partition || io->media->size != sizeof sector
        || io->media->alignment > PAGE
        || firmware_read(io, io->media->id, 1, sizeof sector, sector)) return false;
    uint64_t signature;
    __builtin_memcpy(&signature, sector, 8);
    if (signature != 0x5452415020494645) return false; // "EFI PART" in memory
    // The GPT header stores the 16-byte disk GUID at byte 56.
    info.disk_blocks = io->media->last_block + 1;
    __builtin_memcpy_inline(info.disk_header, sector, sizeof info.disk_header);
    __builtin_memcpy(info.disk_guid, sector + 56, sizeof info.disk_guid);
    return true;
}

static bool boot_source(void *image, const struct system_table *system) {
    static const struct guid loaded = {0x11d295625b1b31a1, 0x3b7269c9a0003f8e};
    static const struct guid path = {0x11d26d3f09576e91, 0x3b7269c9a000398e};
    static const struct guid global = {0x11d293ca8be4df61, 0x8c2b0398e0000daa};
    static const uint16_t current[] = u"BootCurrent";
    // The loaded image describes the file relative to its device. Follow
    // that device handle separately to learn how firmware reached the ESP.
    void *value;
    if (firmware_protocol(image, &loaded, &value) || !value) return false;
    const struct loaded_image *app = value;
    info.image = app->base;
    info.image_bytes = app->bytes;
    info.file_bytes = copy_path(info.file, app->file);
    if (firmware_protocol(app->device, &path, &value)) return false;
    info.device_bytes = copy_path(info.device, value);

    // BootCurrent is an optional boot menu number. The paths above are
    // still useful when that number is absent. Save one board table
    // address until a memory map can prove its backing. The configuration
    // array itself expires at exit.
    uint64_t bytes = sizeof info.boot_current;
    info.have_current = !firmware_variable(current, &global, NULL, &bytes, &info.boot_current)
                        && bytes == sizeof info.boot_current;
    bool found = false;
    for (uint64_t i = 0; i < system->count; ++i) {
        const struct config *c = &system->tables[i];
        if (c->id.lo == PLATFORM_GUID_LOW && c->id.hi == PLATFORM_GUID_HIGH) {
            if (found) return false;
            found = true;
            info.platform_table = c->table;
        }
    }
    return info.file_bytes && info.platform_table && disk_source();
}

// GOP exposes three callable functions followed by a pointer to the
// current mode. We need the mode already driving the screen. No mode
// switches, firmware drawing calls or retained firmware pointers.
struct graphics_info {
    uint32_t version, width, height, format;
    uint32_t masks[4];  // Even direct RGB and BGR modes reserve these slots.
    uint32_t stride;    // Pixels per scan line, including any row padding.
};
struct graphics_mode {
    uint32_t count, index;
    const struct graphics_info *info;
    size_t info_bytes;
    uint64_t base, bytes;
};
struct graphics { uint64_t query, set, blt; const struct graphics_mode *mode; };
static_assert(offsetof(struct graphics_info, stride) == 32);
static_assert(offsetof(struct graphics_mode, base) == 24);
static_assert(offsetof(struct graphics, mode) == 24);

static void display_source(void) {
    // The EFI_GRAPHICS_OUTPUT_PROTOCOL GUID selects the one optional
    // display on this board. On failure leave the zero-initialized record
    // alone. The serial console does not depend on a graphics driver.
    static const struct guid gop = {0x4a3823dc9042a9de, 0x6a5180d0de7afb96};
    void *interface = NULL;
    if (firmware_locate_protocol(&gop, NULL, &interface) || !interface) return;
    const struct graphics_mode *mode = ((const struct graphics *)interface)->mode;
    if (!mode || mode->index >= mode->count || !mode->info
        || mode->info_bytes < sizeof *mode->info || mode->info->version != 0) return;
    info.video.base = mode->base;
    info.video.bytes = mode->bytes;
    info.video.width = mode->info->width;
    info.video.height = mode->info->height;
    info.video.stride = mode->info->stride;
    info.video.format = mode->info->format;
}

// Start here. The PE entry point is selected by /entry:efi_main in
// tools/build.py. UEFI supplies the image handle and EFI system table.
// Until the first exit attempt we can return an ordinary EFI load error.
uint64_t efi_main(void *image, const struct system_table *system) {
    boot_services = system->boot;
    runtime_services = system->runtime;
    info.uefi_revision = system->revision;
    info.firmware_revision = system->firmware_revision;
    if (!boot_source(image, system)) return 0x8000000000000001; // EFI_LOAD_ERROR
    if (BOOT_MONITOR) display_source(); // Finish discovering devices before the final map.
    info.magic = STAGE0;
    info.version = HANDOFF_VERSION;
    info.length = sizeof info;
    info.armed = BOOT_MONITOR ? ARMED : 0;
#ifdef TEST_INVALID_HANDOFF
    // The negative Arm disk follows the real firmware exit and entry.
    // Only the receiving kernel can reject this expired record version.
    info.version = 0;
#endif
    // GetMemoryMap returns a snapshot and a key identifying that snapshot.
    // ExitBootServices accepts only the current key. Even a convenience
    // call that allocates memory between these two calls can invalidate it.
    // Use preallocated storage and restore its full capacity on each retry.
    for (int attempt = 0; attempt < 3; ++attempt) {
        uint64_t key;
        info.map_bytes = sizeof info.map;
        if (firmware_map(&info.map_bytes, info.map, &key, &info.stride, &info.map_version))
            break;
        // This check only reads memory and writes preallocated storage.
        // On a stale key, recheck the new map without touching the tree.
        if (!platform_prepare(&info, attempt != 0)) break;
        uint64_t result = firmware_exit(image, key);
        // Success ends boot services for good. A downward-growing stack
        // starts one byte past the backing array. The first push moves down.
        if (!result) enter(&info, sizeof info, bootstrap.data + sizeof bootstrap.data);
        if (result != 0x8000000000000002) break; // only EFI_INVALID_PARAMETER can retry
    }
    // Firmware might already be partly shut down. Never return or enter.
    cpu_halt();
}
