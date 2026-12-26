// hal/virt/tree.c  |  Discover the memory banks and serial aperture of ArmVirt.
//
// Firmware owns the input bytes. The parser reads them only within the
// supplied extent and returns physical ranges with no borrowed pointers.
// See ../../boot/docs/README.md for the ArmVirt serial checkpoint.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "tree.h"

#define DT_COUNT(a) (sizeof(a) / sizeof *(a))

enum {
    DT_BEGIN = 1, DT_CLOSE = 2, DT_PROP = 3, DT_NOP = 4, DT_END = 9,
    DT_HEADER = 40, DT_LIMIT = 2 * 1024 * 1024, DT_NODES = 128, DT_DEPTH = 16,
    DT_PROPS = 64, DT_NAME = 127, DT_RANGES = 64, DT_NONE = UINT16_MAX
};

struct dt_bytes { const uint8_t *data; uint32_t size; };
struct dt_node { uint32_t offset; uint16_t size, parent; };
struct dt_index {
    struct dt_bytes reserve, structure, strings;
    struct dt_node nodes[DT_NODES];
    unsigned count;
};
struct dt_prop { struct dt_bytes name, value; };
struct dt_cells { uint32_t address, size; };
struct dt_regs {
    struct dt_bytes values;
    struct dt_cells cells;
    unsigned bus, next;
};

static uint32_t dt_u32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint64_t dt_u64(const uint8_t *p) {
    return (uint64_t)dt_u32(p) << 32 | dt_u32(p + 4);
}

static bool dt_header(const uint8_t *tree, size_t available, struct dt_index *dt) {
    if (!tree || available < DT_HEADER || dt_u32(tree) != 0xd00dfeed) return false;
    uint32_t total = dt_u32(tree + 4), structure = dt_u32(tree + 8);
    uint32_t strings = dt_u32(tree + 12), reserve = dt_u32(tree + 16);
    uint32_t version = dt_u32(tree + 20), compatible = dt_u32(tree + 24);
    uint32_t strings_size = dt_u32(tree + 32), structure_size = dt_u32(tree + 36);
    // v17 gives independent lengths for both blocks. The reservation
    // terminator must be found before the structure block starts.
    if (version != 17 || (compatible != 16 && compatible != 17)
        || total > DT_LIMIT || total > available
        || reserve < DT_HEADER || reserve % 8 || structure % 4 || structure_size % 4
        || reserve > structure || structure > strings || strings > total
        || structure_size > strings - structure || !strings_size || strings_size > total - strings
        || tree[strings + strings_size - 1]) return false;
    dt->reserve = (struct dt_bytes){tree + reserve, structure - reserve};
    dt->structure = (struct dt_bytes){tree + structure, structure_size};
    dt->strings = (struct dt_bytes){tree + strings, strings_size};
    dt->count = 0;
    return true;
}

static bool dt_equal(struct dt_bytes a, struct dt_bytes b) {
    if (a.size != b.size) return false;
    for (uint32_t i = 0; i < a.size; ++i)
        if (a.data[i] != b.data[i]) return false;
    return true;
}

#define DT_TEXT(s) ((struct dt_bytes){(const uint8_t *)(s), sizeof(s) - 1})

static bool dt_name(struct dt_bytes block, uint32_t at, bool property, struct dt_bytes *name) {
    if (at >= block.size) return false;
    unsigned n = 0;
    while (n < block.size - at && n <= DT_NAME) {
        uint8_t c = block.data[at + n];
        if (!c) {
            *name = (struct dt_bytes){block.data + at, n};
            return true;
        }
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
            || c == ',' || c == '.' || c == '_' || c == '+' || c == '-'
            || (property && (c == '#' || c == '?')) || (!property && c == '@')) {
            ++n;
            continue;
        }
        break;
    }
    return false;
}

static uint32_t dt_pad(uint32_t size) {
    return (size + 3) & ~3U;
}

static bool dt_skip(struct dt_bytes block, uint32_t *at, uint32_t size) {
    // The input is capped before examining any untrusted size.
    if (size > block.size - *at || dt_pad(size) > block.size - *at) return false;
    // QEMU and firmware can leave unrelated bytes in alignment padding.
    // Only the declared value and the next aligned token carry meaning.
    *at += dt_pad(size);
    return true;
}

static bool dt_read_prop(const struct dt_index *dt, uint32_t *at, struct dt_prop *prop) {
    struct dt_bytes block = dt->structure;
    if (block.size - *at < 8) return false;
    uint32_t bytes = dt_u32(block.data + *at);
    uint32_t name = dt_u32(block.data + *at + 4);
    *at += 8;
    prop->value = (struct dt_bytes){block.data + *at, bytes};
    return dt_name(dt->strings, name, true, &prop->name) && prop->name.size
        && dt_skip(block, at, bytes);
}

static struct dt_bytes dt_node_name(const struct dt_index *dt, unsigned id) {
    return (struct dt_bytes){dt->structure.data + dt->nodes[id].offset, dt->nodes[id].size};
}

static uint32_t dt_props_at(const struct dt_index *dt, unsigned id) {
    return dt->nodes[id].offset + dt_pad(dt->nodes[id].size + 1);
}

static unsigned dt_child(const struct dt_index *dt, unsigned parent, struct dt_bytes name) {
    for (unsigned id = 1; id < dt->count; ++id)
        if (dt->nodes[id].parent == parent && dt_equal(dt_node_name(dt, id), name)) return id;
    return DT_NONE;
}

static bool dt_string(struct dt_bytes value, uint32_t limit, struct dt_bytes *text) {
    if (!value.size || value.size > limit) return false;
    uint32_t n = 0;
    while (n < value.size && value.data[n]) ++n;
    if (!n || n + 1 != value.size) return false;
    *text = (struct dt_bytes){value.data, n};
    return true;
}

static bool dt_valid_property(struct dt_prop prop) {
    if (dt_equal(prop.name, DT_TEXT("status")) || dt_equal(prop.name, DT_TEXT("device_type"))) {
        struct dt_bytes text;
        return dt_string(prop.value, DT_NAME, &text);
    }
    if (dt_equal(prop.name, DT_TEXT("#address-cells")) || dt_equal(prop.name, DT_TEXT("#size-cells")))
        return prop.value.size == 4;
    if (dt_equal(prop.name, DT_TEXT("compatible"))) {
        uint32_t start = 0;
        for (uint32_t i = 0; i < prop.value.size; ++i) {
            if (prop.value.data[i]) continue;
            if (i == start) return false;
            start = i + 1;
        }
        return start && start == prop.value.size;
    }
    return true;
}

static bool dt_structure(struct dt_index *dt) {
    struct dt_bytes block = dt->structure;
    unsigned current = DT_NONE, depth = 0, props = 0;
    bool properties = false;
    uint32_t at = 0;
    while (block.size - at >= 4) {
        uint32_t token = dt_u32(block.data + at);
        at += 4;
        switch (token) {
        case DT_BEGIN: {
            struct dt_bytes name;
            if (!dt_name(block, at, false, &name) || dt->count == DT_NODES || depth == DT_DEPTH
                || (depth ? !name.size : name.size || dt->count)
                || dt_child(dt, current, name) != DT_NONE) return false;
            unsigned id = dt->count++;
            dt->nodes[id] = (struct dt_node){at, name.size, current};
            if (!dt_skip(block, &at, name.size + 1)) return false;
            current = id;
            ++depth;
            props = 0;
            properties = true;
            break;
        }
        case DT_PROP: {
            if (!properties) return false;
            uint32_t prior = dt_props_at(dt, current), stop = at - 4;
            struct dt_prop prop, earlier;
            if (!dt_read_prop(dt, &at, &prop) || ++props > DT_PROPS
                || !dt_valid_property(prop)) return false;
            // Property name offsets may point to a shared string suffix.
            // Compare text to catch duplicates regardless of the offset.
            while (prior < stop) {
                uint32_t kind = dt_u32(block.data + prior);
                prior += 4;
                if (kind == DT_NOP) continue;
                if (!dt_read_prop(dt, &prior, &earlier) || dt_equal(earlier.name, prop.name))
                    return false;
            }
            break;
        }
        case DT_CLOSE:
            if (!depth) return false;
            current = dt->nodes[current].parent;
            --depth;
            properties = false;
            break;
        case DT_NOP:
            break;
        case DT_END:
            return dt->count && !depth && at == block.size;
        default:
            return false;
        }
    }
    return false;
}

static struct dt_bytes dt_property(const struct dt_index *dt, unsigned id, struct dt_bytes name) {
    uint32_t at = dt_props_at(dt, id);
    while (dt->structure.size - at >= 4) {
        uint32_t token = dt_u32(dt->structure.data + at);
        at += 4;
        if (token == DT_NOP) continue;
        struct dt_prop prop;
        if (token != DT_PROP || !dt_read_prop(dt, &at, &prop)) break;
        if (dt_equal(prop.name, name)) return prop.value;
    }
    return (struct dt_bytes){0, 0};
}

#define DT_PROPERTY(dt, id, name) dt_property((dt), (id), DT_TEXT(name))

static bool dt_enabled(const struct dt_index *dt, unsigned id) {
    for (; id != DT_NONE; id = dt->nodes[id].parent) {
        struct dt_bytes value = DT_PROPERTY(dt, id, "status"), text;
        if (value.data && (!dt_string(value, DT_NAME, &text)
            || (!dt_equal(text, DT_TEXT("okay")) && !dt_equal(text, DT_TEXT("ok"))))) return false;
    }
    return true;
}

static unsigned dt_path(const struct dt_index *dt, struct dt_bytes path) {
    if (!path.size || path.data[0] != '/') return DT_NONE;
    unsigned parent = 0;
    uint32_t at = 1;
    for (;;) {
        uint32_t start = at;
        while (at < path.size && path.data[at] != '/') ++at;
        if (at == start) return DT_NONE;
        parent = dt_child(dt, parent, (struct dt_bytes){path.data + start, at - start});
        if (parent == DT_NONE || at == path.size) return parent;
        ++at;
    }
}

static unsigned dt_stdout(const struct dt_index *dt) {
    unsigned chosen = dt_child(dt, 0, DT_TEXT("chosen"));
    struct dt_bytes path;
    if (chosen == DT_NONE || !dt_enabled(dt, chosen)
        || !dt_string(DT_PROPERTY(dt, chosen, "stdout-path"), DT_DEPTH * (DT_NAME + 1), &path))
        return DT_NONE;
    for (uint32_t i = 0; i < path.size; ++i)
        if (path.data[i] == ':') { path.size = i; break; }
    if (!path.size) return DT_NONE;
    if (path.data[0] != '/') {
        unsigned aliases = dt_child(dt, 0, DT_TEXT("aliases"));
        if (aliases == DT_NONE || !dt_enabled(dt, aliases)
            || !dt_string(dt_property(dt, aliases, path), DT_DEPTH * (DT_NAME + 1), &path))
            return DT_NONE;
    }
    return dt_path(dt, path);
}

static bool dt_compatible(struct dt_bytes value, struct dt_bytes name) {
    bool found = false;
    uint32_t first = 0;
    for (uint32_t i = 0; i < value.size; ++i) {
        if (value.data[i]) continue;
        if (i == first) return false;
        if (dt_equal((struct dt_bytes){value.data + first, i - first}, name)) found = true;
        first = i + 1;
    }
    return found && first == value.size;
}

static bool dt_cells(const struct dt_index *dt, unsigned id, struct dt_cells *cells) {
    struct dt_bytes address = DT_PROPERTY(dt, id, "#address-cells");
    struct dt_bytes size = DT_PROPERTY(dt, id, "#size-cells");
    if ((address.data && address.size != 4) || (size.data && size.size != 4)) return false;
    // The cell sizes belong to the bus and apply to its direct children.
    cells->address = address.data ? dt_u32(address.data) : 2;
    cells->size = size.data ? dt_u32(size.data) : 1;
    return cells->address >= 1 && cells->address <= 2 && cells->size >= 1 && cells->size <= 2;
}

static uint64_t dt_number(const uint8_t *p, unsigned cells) {
    return cells == 2 ? dt_u64(p) : dt_u32(p);
}

static bool dt_fits(struct span s, unsigned cells) {
    return s.bytes && s.bytes <= UINT64_MAX - s.base
        && (cells == 2 || s.base + s.bytes <= (1ULL << 32));
}

static bool dt_overlaps(struct span a, struct span b) {
    return a.bytes && b.bytes && a.base < b.base + b.bytes && b.base < a.base + a.bytes;
}

static bool dt_contains(struct span outer, struct span inner) {
    return inner.base >= outer.base && inner.base + inner.bytes <= outer.base + outer.bytes;
}

static bool dt_translate(const struct dt_index *dt, unsigned bus, struct span *span) {
    while (bus) {
        unsigned parent = dt->nodes[bus].parent;
        struct dt_bytes ranges = DT_PROPERTY(dt, bus, "ranges");
        struct dt_cells child, host;
        if (!ranges.data || !dt_cells(dt, bus, &child) || !dt_cells(dt, parent, &host)) return false;
        if (!ranges.size) {
            // An explicitly empty range list means identity translation.
            if (!dt_fits(*span, host.address)) return false;
        } else {
            uint32_t stride = 4 * (child.address + host.address + child.size);
            if (ranges.size % stride || ranges.size / stride > DT_RANGES) return false;
            uint64_t translated = 0;
            bool matched = false;
            for (uint32_t at = 0; at < ranges.size; at += stride) {
                const uint8_t *p = ranges.data + at;
                uint64_t base = dt_number(p, child.address);
                p += child.address * 4;
                uint64_t target = dt_number(p, host.address);
                p += host.address * 4;
                uint64_t length = dt_number(p, child.size);
                struct span from = {base, length}, to = {target, length};
                if (!dt_fits(from, child.address) || !dt_fits(to, host.address)) return false;
                if (!dt_overlaps(from, *span)) continue;
                if (matched || !dt_contains(from, *span)) return false;
                translated = target + (span->base - base);
                matched = true;
            }
            if (!matched) return false;
            span->base = translated;
        }
        bus = parent;
    }
    return true;
}

static bool dt_registers(const struct dt_index *dt, unsigned id, struct dt_regs *regs) {
    struct dt_cells cells;
    unsigned bus = dt->nodes[id].parent;
    if (bus == DT_NONE || !dt_cells(dt, bus, &cells)) return false;
    struct dt_bytes values = DT_PROPERTY(dt, id, "reg");
    if (!values.size || values.size % (4 * (cells.address + cells.size))) return false;
    *regs = (struct dt_regs){values, cells, bus, 0};
    return true;
}

static bool dt_next_reg(const struct dt_index *dt, struct dt_regs *regs, struct span *s) {
    const uint8_t *p = regs->values.data + regs->next;
    *s = (struct span){dt_number(p, regs->cells.address),
                       dt_number(p + 4 * regs->cells.address, regs->cells.size)};
    regs->next += 4 * (regs->cells.address + regs->cells.size);
    return dt_fits(*s, regs->cells.address) && dt_translate(dt, regs->bus, s);
}

static bool dt_page_span(struct span s) {
    return !((s.base | s.bytes) % PAGE);
}

static bool dt_insert_span(struct span *slots, unsigned count, struct span s) {
    unsigned at = 0;
    while (at < count && slots[at].bytes && slots[at].base < s.base) ++at;
    if (slots[count - 1].bytes || (at && dt_overlaps(slots[at - 1], s))
        || dt_overlaps(slots[at], s)) return false;
    for (unsigned i = count - 1; i > at; --i) slots[i] = slots[i - 1];
    slots[at] = s;
    return true;
}

static bool dt_save_reserved(struct memory_profile *memory, struct span s, struct span bank) {
    struct span *slots = memory->reserved;
    unsigned count = DT_COUNT(memory->reserved), at = 0;
    uint64_t end = s.base + s.bytes, bank_end = bank.base + bank.bytes;
    while (at < count && slots[at].bytes
           && (slots[at].base < bank.base || slots[at].base + slots[at].bytes < s.base)) ++at;
    unsigned next = at;
    // Collapse page rounding overlap and adjacent reservations within
    // this bank so the ledger can subtract each page exactly once.
    while (next < count && slots[next].bytes && slots[next].base < bank_end
           && slots[next].base <= end) {
        if (slots[next].base < s.base) s.base = slots[next].base;
        uint64_t last = slots[next].base + slots[next].bytes;
        if (last > end) end = last;
        ++next;
    }
    s.bytes = end - s.base;
    if (next == at) return dt_insert_span(slots, count, s);

    slots[at] = s;
    ++at;
    for (; next < count; ++next, ++at) slots[at] = slots[next];
    for (; at < count; ++at) slots[at] = (struct span){0, 0};
    return true;
}

static bool dt_reserve_ram(struct memory_profile *memory, struct span raw) {
    if (!dt_fits(raw, 2) || raw.base + raw.bytes > UINT64_MAX - (PAGE - 1)) return false;
    uint64_t base = raw.base & ~(uint64_t)(PAGE - 1);
    uint64_t end = (raw.base + raw.bytes + PAGE - 1) & ~(uint64_t)(PAGE - 1);
    for (unsigned i = 0; i < DT_COUNT(memory->banks) && base < end; ++i) {
        struct span bank = memory->banks[i];
        uint64_t bank_end = bank.base + bank.bytes;
        if (base >= bank_end) continue;
        if (base < bank.base) return false;
        uint64_t limit = bank_end < end ? bank_end : end;
        if (!dt_save_reserved(memory, (struct span){base, limit - base}, bank)) return false;
        base = limit;
    }
    return base == end;
}

static bool dt_reserve_map(const struct dt_index *dt, struct memory_profile *memory) {
    for (unsigned i = 0; i <= DT_RANGES && i < dt->reserve.size / 16; ++i) {
        const uint8_t *p = dt->reserve.data + i * 16;
        struct span s = {dt_u64(p), dt_u64(p + 8)};
        if (!s.base && !s.bytes) return true;
        if (i == DT_RANGES || !dt_reserve_ram(memory, s)) return false;
    }
    return false;
}

static bool dt_reserved_memory(const struct dt_index *dt, struct memory_profile *memory) {
    unsigned reserved = dt_child(dt, 0, DT_TEXT("reserved-memory"));
    if (reserved == DT_NONE || !dt_enabled(dt, reserved)) return true;
    struct dt_bytes ranges = DT_PROPERTY(dt, reserved, "ranges");
    struct dt_cells root, cells;
    if (!ranges.data || ranges.size || !DT_PROPERTY(dt, reserved, "#address-cells").data
        || !DT_PROPERTY(dt, reserved, "#size-cells").data
        || !dt_cells(dt, 0, &root) || !dt_cells(dt, reserved, &cells)
        || root.address != cells.address || root.size != cells.size) return false;
    for (unsigned id = reserved + 1; id < dt->count; ++id) {
        if (dt->nodes[id].parent != reserved || !dt_enabled(dt, id)) continue;
        struct dt_regs regs;
        // This checkpoint cannot allocate a dynamic reservation.
        if (!dt_registers(dt, id, &regs)) return false;
        while (regs.next < regs.values.size) {
            struct span s;
            if (!dt_next_reg(dt, &regs, &s) || !dt_reserve_ram(memory, s)) return false;
        }
    }
    return true;
}

static bool dt_device_evidence(const struct dt_index *dt, struct memory_profile *memory,
                               struct span uart) {
    for (unsigned id = 1; id < dt->count; ++id) {
        if (dt->nodes[id].parent) continue;
        struct dt_bytes list = DT_PROPERTY(dt, id, "compatible");
        bool flash = dt_compatible(list, DT_TEXT("cfi-flash"));
        bool rtc = dt_compatible(list, DT_TEXT("arm,pl031"));
        if (!flash && !rtc) continue;
        // ArmVirt firmware can retain flash and RTC and mark their nodes
        // disabled. These extents explain external firmware map records.
        // Only the selected, enabled console can authorize register I/O.
        struct dt_regs regs;
        if (!dt_registers(dt, id, &regs)) return false;
        while (regs.next < regs.values.size) {
            struct span s;
            if (!dt_next_reg(dt, &regs, &s) || !dt_page_span(s) || dt_overlaps(uart, s)
                || (rtc && regs.next != regs.values.size)) return false;
            for (unsigned i = 0; i < DT_COUNT(memory->banks); ++i)
                if (dt_overlaps(memory->banks[i], s)) return false;
            if (!dt_insert_span(memory->devices, DT_COUNT(memory->devices), s)) return false;
        }
    }
    return true;
}

bool virt_tree(const uint8_t *tree, size_t available, struct virt_resources *out) {
    if (!out) return false;
    __builtin_memset_inline(out, 0, sizeof *out);
    struct dt_index dt;
    if (!dt_header(tree, available, &dt) || !dt_structure(&dt)) return false;
    unsigned console = dt_stdout(&dt);
    if (console == DT_NONE || !dt_enabled(&dt, console)
        || !dt_compatible(DT_PROPERTY(&dt, console, "compatible"), DT_TEXT("arm,pl011"))) return false;

    for (unsigned id = 1; id < dt.count; ++id) {
        struct dt_bytes type;
        if (!dt_string(DT_PROPERTY(&dt, id, "device_type"), DT_NAME, &type)
            || !dt_equal(type, DT_TEXT("memory")) || !dt_enabled(&dt, id)) continue;
        struct dt_regs regs;
        if (!dt_registers(&dt, id, &regs)) return false;
        while (regs.next < regs.values.size) {
            struct span bank;
            if (!dt_next_reg(&dt, &regs, &bank) || !dt_page_span(bank)
                || !dt_insert_span(out->memory.banks, DT_COUNT(out->memory.banks), bank)) return false;
        }
    }
    struct dt_regs regs;
    struct span uart;
    if (!out->memory.banks[0].bytes || !dt_registers(&dt, console, &regs)
        || !dt_next_reg(&dt, &regs, &uart) || regs.next != regs.values.size
        || !uart.base || !dt_page_span(uart) || uart.base + uart.bytes > UINTPTR_MAX) return false;
    for (unsigned i = 0; i < DT_COUNT(out->memory.banks); ++i)
        if (dt_overlaps(out->memory.banks[i], uart)) return false;
    if (!dt_reserve_map(&dt, &out->memory) || !dt_reserved_memory(&dt, &out->memory)
        || !dt_device_evidence(&dt, &out->memory, uart)) return false;
    out->uart = uart;
    return true;
}
