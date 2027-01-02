// monitor/buffers/buffers.c  |  Own a bounded, page-backed pool for Stage 0.
//
// All storage lives in the linked image. The HAL maps it as writable
// supervisor data. No firmware allocation or swap. See monitor/docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "buffers.h"
#include <md/hal/stage0.h>

// A page can belong to just one buffer. The map gives constant-time
// access even if `drop` left holes between live reservations. Each map
// costs 512 two-byte indices. All sixteen together occupy 16 KiB.
enum { POOL_PAGES = POOL_BYTES / PAGE };
static_assert(POOL_BYTES % PAGE == 0 && POOL_PAGES <= UINT16_MAX);
alignas(PAGE) static uint8_t pool[POOL_PAGES][PAGE];
static bool taken[POOL_PAGES];
static unsigned reserved;
static buffer_id last_id;

struct slot {
    struct buffer_info info;
    uint16_t pages[POOL_PAGES];
    size_t required;
    bool failed, pinned;
};
static struct slot slots[BUFFER_COUNT];

size_t buffer_free_bytes(void) {
    return (POOL_PAGES - reserved) * PAGE;
}

static bool valid_name(const char *input) {
    unsigned n = 0;
    for (; *input; ++input) {
        char c = *input;
        bool letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        bool extra = (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
        // Never truncate a name. Two different long names could collide.
        if (n == NAME_LIMIT || !(letter || (n && extra))) return false;
        ++n;
    }
    return n != 0;
}

static bool capacity_bytes(const char *s, size_t *out) {
    size_t count = 0;
    while (*s >= '0' && *s <= '9') {
        unsigned digit = *s++ - '0';
        // Check BEFORE multiplying or adding. A wrapped request could
        // look small enough for a reservation of just one page.
        if (count > (SIZE_MAX - digit) / 10) return false;
        count = count * 10 + digit;
    }
    size_t factor = 1;
    if (*s) {
        if (s[1]) return false;
        if (*s == 'K' || *s == 'k') factor = 1024;
        else if (*s == 'M' || *s == 'm') factor = 1024 * 1024;
        else return false;
    }
    if (!count || count > SIZE_MAX / factor) return false;
    *out = count * factor;
    return true;
}

static buffer_id lookup(const char *name) {
    for (unsigned i = 0; i < BUFFER_COUNT; ++i) {
        const struct buffer_info *b = &slots[i].info;
        if (!b->id) continue;
        unsigned j = 0;
        while (name[j] && name[j] == b->name[j]) ++j;
        if (name[j] == b->name[j]) return b->id;
    }
    return 0;
}

buffer_id buffer_find(const char *input) {
    return valid_name(input) ? lookup(input) : 0;
}

// Resolve the live ID on EVERY operation. A dropped ID can never address
// the next occupant of its slot. Refuse creation before IDs would wrap.
static struct slot *resolve(buffer_id id) {
    if (id)
        for (unsigned i = 0; i < BUFFER_COUNT; ++i)
            if (slots[i].info.id == id) return &slots[i];
    return NULL;
}

bool buffer_describe(unsigned index, struct buffer_info *out) {
    if (index >= BUFFER_COUNT || !slots[index].info.id) return false;
    const struct buffer_info *b = &slots[index].info;
    for (unsigned i = 0; i <= NAME_LIMIT; ++i) out->name[i] = b->name[i];
    out->id = b->id;
    out->state = b->state;
    out->capacity = b->capacity;
    out->length = b->length;
    return true;
}

static unsigned pages_for(size_t capacity) {
    // Only positive capacities within the pool reach this point.
    return 1 + (capacity - 1) / PAGE;
}

const char *buffer_create(const char *name, const char *capacity) {
    size_t bytes;
    if (!valid_name(name)) return "Invalid buffer name";
    if (lookup(name)) return "Buffer already exists";
    if (!capacity_bytes(capacity, &bytes)) return "Invalid buffer capacity";
    if (bytes > buffer_free_bytes()) return "Not enough buffer RAM";
    if (last_id == UINT64_MAX) return "Buffer IDs exhausted";
    unsigned index = 0;
    while (index < BUFFER_COUNT && slots[index].info.id) ++index;
    if (index == BUFFER_COUNT) return "Buffer slots full";

    // All failure paths precede the first mutation. Only this thread can
    // reserve pages. The free count proves the scan will find enough.
    struct slot *s = &slots[index];
    unsigned count = pages_for(bytes), found = 0;
    for (unsigned p = 0; p < POOL_PAGES && found < count; ++p) {
        if (taken[p]) continue;
        s->pages[found++] = p;
        taken[p] = true;
    }
    reserved += count;
    for (unsigned i = 0; ; ++i) {
        s->info.name[i] = name[i];
        if (!name[i]) break;
    }
    s->info.length = 0;
    s->info.capacity = bytes;
    s->info.state = EMPTY;
    s->failed = false;
    s->info.id = ++last_id; // Publish last.
    return NULL;
}

const char *buffer_drop(buffer_id id) {
    struct slot *s = resolve(id);
    if (!s) return "No such buffer";
    if (s->info.state == IN_USE) return "Buffer in use";
    unsigned count = pages_for(s->info.capacity);
    s->info.id = 0;
    for (unsigned i = 0; i < count; ++i) {
        unsigned p = s->pages[i];
        // Clear the whole page, including any slack in the last page.
        // Volatile stores keep the wipe even though the next reservation
        // begins with zero readable bytes.
        volatile uint8_t *data = pool[p];
        for (unsigned j = 0; j < PAGE; ++j) data[j] = 0;
        taken[p] = false;
    }
    reserved -= count;
    for (unsigned i = 0; i <= NAME_LIMIT; ++i) s->info.name[i] = 0;
    return NULL;
}

size_t buffer_capacity(buffer_id id) {
    struct slot *s = resolve(id);
    return s ? s->info.capacity : 0;
}

const char *buffer_export(buffer_id id, bool diagnostic, size_t *length) {
    struct slot *s = resolve(id);
    if (!s) return "No such buffer";
    if (s->info.state == IN_USE) return "Buffer in use";
    if (s->info.state == EMPTY) return "Buffer is empty";
    if (diagnostic && s->info.state != INCOMPLETE) return "DUMP requires incomplete output";
    if (!diagnostic && s->info.state != COMPLETE) return "Incomplete output. Use dump";
    *length = s->info.length;
    return NULL;
}

static const char *can_begin(const struct slot *s, size_t required) {
    if (!s) return "No such buffer";
    if (s->info.state != EMPTY) return "Buffer is not empty";
    if (required > s->info.capacity) return "Exceeds buffer capacity";
    return NULL;
}

static void begin(struct slot *s, size_t required) {
    s->required = required;
    s->info.state = IN_USE;
}

const char *buffer_begin(buffer_id id, size_t required) {
    struct slot *s = resolve(id);
    const char *error = can_begin(s, required);
    if (!error) begin(s, required);
    return error;
}

const char *buffer_begin_pair(buffer_id output, buffer_id diagnostics) {
    // The Monitor is the sole owner. No other command can change a
    // validated slot between this check and starting the two producers.
    struct slot *data = resolve(output), *log = resolve(diagnostics);
    const char *error = can_begin(data, 0);
    if (!error) error = can_begin(log, 0);
    if (error) return error;
    if (data == log) return "Output and diagnostics must differ";
    begin(data, 0);
    begin(log, 0);
    return NULL;
}

// Translate a byte offset only AFTER checking length or capacity. The
// quotient selects a logical page, the remainder a byte inside that page.
static uint8_t *at(struct slot *s, size_t offset) {
    return &pool[s->pages[offset / PAGE]][offset % PAGE];
}

// The private MDL0 format uses little-endian counts even across page
// boundaries. The caller proves room for every field before copying.
static void object_word(struct slot *s, size_t offset, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) *at(s, offset + i) = value >> (8*i);
}

const char *buffer_objects(buffer_id output, const buffer_id *inputs, unsigned count, unsigned *bad) {
    enum { LIMIT = 256 * 1024 };
    *bad = 0;
    if (count < 2 || count > OBJECT_INPUTS) return "Expected two to four objects";
    struct slot *dest = resolve(output), *source[OBJECT_INPUTS];
    if (!dest) return "No such destination";

    // Charge all framing first. LD owns object format and ABI checks.
    // Take only the produced bytes, in caller order, with no padding.
    size_t total = 8 + 4 * count;
    for (unsigned i = 0; i < count; ++i) {
        *bad = i + 1;
        source[i] = resolve(inputs[i]);
        if (!source[i]) return "No such buffer";
        if (source[i] == dest) return "Aliases destination";
        for (unsigned j = 0; j < i; ++j)
            if (source[i] == source[j]) return "Repeated input";
        const struct buffer_info *b = &source[i]->info;
        if (b->state != COMPLETE || !b->length) return "Expected complete nonempty buffer";
        if (b->length > LIMIT - total) return "Exceeds 256 KiB including framing";
        total += b->length;
    }
    *bad = 0;
    const char *error = can_begin(dest, total);
    if (error) return error;

    // The command loop owns these disjoint reservations until return.
    // No allocation, transfers or fallible operations remain. Publish
    // the length and completeness only after the last byte is in place.
    begin(dest, total);
    object_word(dest, 0, 0x304c444d); // MDL0
    object_word(dest, 4, count);
    size_t cursor = 8;
    for (unsigned i = 0; i < count; ++i) {
        size_t n = source[i]->info.length;
        object_word(dest, cursor, n);
        cursor += 4;
        for (size_t j = 0; j < n; ++j) *at(dest, cursor++) = *at(source[i], j);
    }
    dest->info.length = cursor;
    dest->info.state = COMPLETE;
    return NULL;
}

const char *buffer_place(buffer_id id, uint8_t *page, uintptr_t origin, size_t *length) {
    size_t bytes;
    const char *error = buffer_export(id, false, &bytes);
    if (error) return error;
    if (!bytes) return "No bytes to place";

    // Subtract before comparing. Never add a length to an untrusted
    // origin. Even an address near UINTPTR_MAX must not wrap into RAM.
    uintptr_t base = (uintptr_t)page;
    if (origin < base || origin - base >= PAGE || bytes > PAGE - (origin - base))
        return "Outside physical scratch. See status";

    // The sole command loop holds the source stable through the last
    // byte. Copy only its produced length, leaving both neighbors alone.
    struct slot *source = resolve(id);
    size_t offset = origin - base;
    for (size_t i = 0; i < bytes; ++i) page[offset + i] = *at(source, i);
    *length = bytes;
    return NULL;
}

// A program borrows a COMPLETE image or input immutably. It stays busy
// to `drop` and `save` through suspension and never becomes appendable.
bool buffer_pin(buffer_id id, bool acquire) {
    struct slot *s = resolve(id);
    if (!s || s->pinned == acquire || (acquire && s->info.state != COMPLETE)) return false;
    s->pinned = acquire;
    s->info.state = acquire ? IN_USE : COMPLETE;
    return true;
}

bool buffer_cancel_begin(buffer_id id) {
    struct slot *s = resolve(id);
    if (!s || s->pinned || s->info.state != IN_USE || s->info.length || s->failed) return false;
    s->required = 0;
    s->info.state = EMPTY;
    return true;
}

bool buffer_append(buffer_id id, uint8_t byte) {
    struct slot *s = resolve(id);
    if (!s || s->pinned || s->info.state != IN_USE) return false;
    if (s->failed || s->info.length >= s->info.capacity) {
        s->failed = true;
        return false;
    }
    *at(s, s->info.length) = byte;
    ++s->info.length;
    return true;
}

bool buffer_finish(buffer_id id, bool success) {
    struct slot *s = resolve(id);
    if (!s || s->pinned || s->info.state != IN_USE) return false;
    // A producer can stop early or ignore a short write. Keep the actual
    // prefix for inspection even if it incorrectly reports success.
    bool complete = success && !s->failed && s->info.length >= s->required;
    s->info.state = complete ? COMPLETE : INCOMPLETE;
    return s->info.state == COMPLETE;
}

bool buffer_read(buffer_id id, size_t offset, uint8_t *out) {
    struct slot *s = resolve(id);
    if (!s || offset >= s->info.length) return false;
    *out = *at(s, offset);
    return true;
}

bool stage0_stream_append(stream_reservation id, uint8_t byte) {
    return buffer_append(id, byte);
}

bool stage0_stream_read(stream_reservation id, size_t offset, uint8_t *out) {
    return buffer_read(id, offset, out);
}
