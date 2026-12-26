// monitor/program.c | Bounded Stage 0 PE32+ validator and text copier.
// Input is an immutable complete monitor buffer. This module stages
// validated bytes; Process owns the executable page. See docs/program.md. No libc or image-controlled pointers.
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
#include "program.h"
#include "target.h"

static bool read_u8(buffer_id id, size_t length, size_t at, uint8_t *out) {
    return at < length && buffer_read(id, at, out);
}
static bool read_u16(buffer_id id, size_t length, size_t at, uint16_t *out) {
    uint8_t a, b;
    if (at > length || length - at < 2 || !buffer_read(id, at, &a) ||
        !buffer_read(id, at + 1, &b)) return false;
    *out = (uint16_t)a | (uint16_t)((uint16_t)b << 8);
    return true;
}
static bool read_u32(buffer_id id, size_t length, size_t at, uint32_t *out) {
    uint16_t a, b;
    if (!read_u16(id, length, at, &a) || !read_u16(id, length, at + 2, &b)) return false;
    *out = (uint32_t)a | ((uint32_t)b << 16);
    return true;
}
static bool read_u64(buffer_id id, size_t length, size_t at, uint64_t *out) {
    uint32_t a, b;
    if (!read_u32(id, length, at, &a) || !read_u32(id, length, at + 4, &b)) return false;
    *out = (uint64_t)a | ((uint64_t)b << 32);
    return true;
}
static bool bytes_equal(buffer_id id, size_t length, size_t at, const char *s, unsigned n) {
    uint8_t byte;
    for (unsigned i = 0; i < n; ++i)
        if (!read_u8(id, length, at + i, &byte) || byte != (uint8_t)s[i]) return false;
    return true;
}
static void clear_page(uint8_t *page) {
    volatile uint8_t *p = page;
    for (unsigned i = 0; i < 4096; ++i) p[i] = 0;
}

static uint8_t staged[4096];

const char *program_load(buffer_id id, struct program_image *out) {
    *out = (struct program_image){0};
    const struct program_target *target = &program_target;
    if (!target->enabled || !target->entry_alignment) return "No user entry ABI";
    size_t length;
    uint8_t byte;
    uint16_t machine, sections, optional_bytes, magic, characteristics;
    uint32_t pe, entry_rva, section_alignment, file_alignment, image_size, headers_size;
    uint32_t section_rva, virtual_size, raw_size, raw_offset, section_flags, directories;
    uint64_t image_base, stack_reserve, stack_commit;
    if (!id) return "No such buffer";
    const char *error = buffer_export(id, false, &length);
    if (error) return error;
    clear_page(staged);
    if (length < 64 || !read_u16(id, length, 0, &magic) || magic != 0x5a4d)
        return "Missing DOS MZ header";
    if (!read_u32(id, length, 0x3c, &pe) || pe < 64 || pe > length || length - pe < 24)
        return "Truncated PE header";
    if (!bytes_equal(id, length, pe, "PE\0\0", 4)) return "Invalid PE signature";
    if (!read_u16(id, length, pe + 4, &machine) || machine != target->machine)
        return "Unsupported PE machine";
    if (!read_u16(id, length, pe + 6, &sections) || sections != 1 ||
        !read_u16(id, length, pe + 20, &optional_bytes) || optional_bytes != 240 ||
        !read_u16(id, length, pe + 22, &characteristics)) return "Unsupported PE layout";
    if (characteristics != 0x0022) return "Unsupported PE characteristics";
    size_t opt = (size_t)pe + 24;
    if (opt > length || length - opt < optional_bytes)
        return "Truncated PE optional header";
    if (!read_u16(id, length, opt, &magic) || magic != 0x20b ||
        !read_u32(id, length, opt + 16, &entry_rva) ||
        !read_u64(id, length, opt + 24, &image_base) ||
        !read_u32(id, length, opt + 32, &section_alignment) ||
        !read_u32(id, length, opt + 36, &file_alignment) ||
        !read_u32(id, length, opt + 56, &image_size) ||
        !read_u32(id, length, opt + 60, &headers_size) ||
        !read_u64(id, length, opt + 72, &stack_reserve) ||
        !read_u64(id, length, opt + 80, &stack_commit) ||
        !read_u32(id, length, opt + 108, &directories)) return "Truncated PE fields";
    // Only a static native image is executable here. Keep even the
    // section table wholly inside the declared header extent.
    uint16_t subsystem;
    uint32_t relocations;
    if (!read_u16(id, length, opt + 68, &subsystem) || subsystem != target->subsystem ||
        headers_size < opt + optional_bytes + 40) return "Unsupported PE header";
    if (image_base != target->base || section_alignment != 4096 ||
        (file_alignment != 512 && file_alignment != 4096) || image_size != (uint64_t)target->text_rva + PAGE ||
        !headers_size || headers_size > length || stack_reserve != 4096 ||
        headers_size % file_alignment || stack_commit != 4096 || directories != 0)
        return "Unsupported PE requirements";
    size_t sh = opt + optional_bytes;
    if (sh > length || length - sh < 40 || !read_u32(id, length, sh + 24, &relocations) || relocations ||
        !read_u16(id, length, sh + 32, &machine) || machine ||
        !read_u32(id, length, sh + 8, &virtual_size) ||
        !read_u32(id, length, sh + 12, &section_rva) ||
        !read_u32(id, length, sh + 16, &raw_size) ||
        !read_u32(id, length, sh + 20, &raw_offset) ||
        !read_u32(id, length, sh + 36, &section_flags)) return "Invalid .text section";
    // File ranges alone cannot catch a header that crosses into
    // the section once both are placed at their in-memory RVAs.
    if (headers_size > section_rva) return "PE headers overlap code";
    if (!bytes_equal(id, length, sh, ".text\0\0\0", 8) ||
        !virtual_size || virtual_size > 4096 || section_rva != target->text_rva ||
        !raw_size || raw_size > 4096 || raw_size < virtual_size ||
        (raw_size & (file_alignment - 1)) || raw_offset != headers_size ||
        raw_offset > length || raw_size > length - raw_offset ||
        raw_offset + raw_size != length ||
        section_flags != 0x60000020 || entry_rva < section_rva ||
        entry_rva - section_rva >= virtual_size || entry_rva % target->entry_alignment)
        return "Unsupported .text bounds or permissions";
    // A file-aligned raw extent may exceed the logical code. Only initialized
    // logical bytes are copied; all remaining page bytes stay zero.
    for (uint32_t i = 0; i < virtual_size; ++i) {
        if (!buffer_read(id, (size_t)raw_offset + i, &byte)) return "Truncated .text bytes";
        staged[i] = byte;
    }
    *out = (struct program_image){staged, virtual_size, entry_rva - section_rva};
    return NULL;
}
