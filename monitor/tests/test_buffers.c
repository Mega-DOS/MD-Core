// monitor/tests/test_buffers.c  |  Exercise monitor buffer lifetimes on the host.
//
// Run the guest's actual pool and producer API. No physical addresses
// or test-only entry points are needed. See ../docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../buffers.h"
#include "../hex.h"
#include "../../boot/stage0.h"

static void creation(void) {
    assert(buffer_free_bytes() == POOL_BYTES);
    assert(!buffer_create("Source", "64k"));
    assert(!buffer_create("OBJECT", "1M"));
    const size_t left = POOL_BYTES - 65536 - 1048576;
    assert(buffer_free_bytes() == left);
    buffer_id source = buffer_find("sOuRcE");
    struct buffer_info info;
    assert(source && buffer_describe(0, &info) && info.id == source);
    assert(!strcmp(info.name, "SOURCE") && info.capacity == 65536);
    assert(!info.length && info.state == EMPTY);
    assert(buffer_describe(1, &info) && info.capacity == 1048576);
    assert(!buffer_describe(BUFFER_COUNT, &info));
    assert(buffer_create("source", "1"));

    const char *bad_names[] = {"", ".", "1", "A B", "A/B", "A\\B", "ABCDEFGHIJKLMNOPQ", "A\xff"};
    for (unsigned i = 0; i < sizeof bad_names / sizeof *bad_names; ++i)
        assert(buffer_create(bad_names[i], "1"));
    // Both the decimal accumulator and the suffix multiply can wrap to
    // a small positive size. A simple "does it fit?" check would miss it.
    const char *bad_sizes[] = {
        "", "0", "-1", "+1", "1.5K", "K", "1KiB", "1KK", "1G", "960KX",
        "18446744073709551617", "18014398509481985K", "17592186044417M", "983041"
    };
    for (unsigned i = 0; i < sizeof bad_sizes / sizeof *bad_sizes; ++i) {
        assert(buffer_create("NEXT", bad_sizes[i]));
        assert(!buffer_find("NEXT") && buffer_free_bytes() == left);
    }
    assert(buffer_find("source") == source && !buffer_describe(2, &info));
    assert(!buffer_drop(source) && !buffer_drop(buffer_find("object")));
    assert(!buffer_create("ABCDEFGHIJKLMNOP", "0001"));
    assert(buffer_free_bytes() == POOL_BYTES - PAGE);
    assert(!buffer_drop(buffer_find("abcdefghijklmnop")));
}

static void lifetime(void) {
    assert(!buffer_create("A.1", "1"));
    buffer_id old = buffer_find("a.1");
    uint8_t byte = 0xcc;
    assert(!buffer_read(old, 0, &byte) && byte == 0xcc);
    size_t length = 99;
    assert(buffer_export(old, false, &length) && buffer_export(old, true, &length));
    assert(buffer_begin(old, 2)); // Too large, still empty.
    assert(!buffer_begin(old, 0));
    struct buffer_info info;
    assert(buffer_describe(0, &info) && info.state == IN_USE);
    assert(buffer_drop(old) && buffer_begin(old, 0));
    assert(buffer_export(old, false, &length) && buffer_export(old, true, &length));
    assert(length == 99);
    assert(buffer_append(old, 0xa5) && !buffer_append(old, 0x5a));
    assert(!buffer_finish(old, true)); // Producer ignored the short write.
    assert(buffer_describe(0, &info) && info.state == INCOMPLETE && info.length == 1);
    assert(buffer_export(old, false, &length) && !buffer_export(old, true, &length));
    assert(length == 1);
    assert(buffer_read(old, 0, &byte) && byte == 0xa5);
    assert(!buffer_read(old, 1, &byte) && !buffer_read(old, SIZE_MAX, &byte));
    assert(buffer_begin(old, 0) && !buffer_drop(old));

    // Same slot, name and backing page. Even while the replacement has
    // an active writer, no operation through the old ID may reach it.
    assert(!buffer_create("A.1", "1"));
    buffer_id fresh = buffer_find("A.1");
    assert(fresh && fresh != old && buffer_begin(old, 0));
    assert(!buffer_read(fresh, 0, &byte));
    assert(!buffer_begin(fresh, 1));
    assert(!buffer_append(old, 0xff) && !buffer_finish(old, true));
    assert(buffer_append(fresh, 0x42) && buffer_finish(fresh, true));
    assert(!buffer_read(old, 0, &byte) && buffer_drop(old));
    assert(buffer_export(old, false, &length) && buffer_export(old, true, &length));
    assert(!buffer_export(fresh, false, &length) && length == 1);
    assert(buffer_export(fresh, true, &length));
    assert(buffer_read(fresh, 0, &byte) && byte == 0x42);
    assert(buffer_begin(fresh, 1) && !buffer_append(fresh, 0));
    assert(!buffer_drop(fresh));

    assert(!buffer_create("SHORT", "2"));
    buffer_id short_id = buffer_find("SHORT");
    assert(!buffer_begin(short_id, 2) && buffer_append(short_id, 0xff));
    assert(!buffer_finish(short_id, true) && buffer_describe(0, &info));
    assert(info.state == INCOMPLETE && info.length == 1);
    assert(!buffer_drop(short_id));

    // Empty, complete zero-length and aborted zero-length are distinct.
    for (unsigned success = 0; success < 2; ++success) {
        assert(!buffer_create("ZERO", "1"));
        buffer_id id = buffer_find("ZERO");
        assert(!buffer_begin(id, 0) && buffer_finish(id, success) == success);
        assert(buffer_describe(0, &info) && info.length == 0);
        assert(info.state == (success ? COMPLETE : INCOMPLETE));
        assert(!buffer_read(id, 0, &byte) && !buffer_drop(id));
    }
}

static void reuse(void) {
    // Leave a live page between two holes, then use every free page.
    // The second byte range of BIG must skip the live reservation.
    assert(!buffer_create("FIRST", "1"));
    assert(!buffer_create("KEEP", "1"));
    buffer_id keep = buffer_find("KEEP");
    assert(!buffer_begin(keep, 1) && buffer_append(keep, 0xee));
    assert(!buffer_drop(buffer_find("FIRST")));
    assert(!buffer_create("BIG", "2044K"));
    buffer_id big = buffer_find("BIG");
    assert(!buffer_free_bytes() && buffer_create("EXTRA", "1"));
    assert(!buffer_begin(big, POOL_BYTES - PAGE));
    for (size_t i = 0; i < POOL_BYTES - PAGE; ++i)
        assert(buffer_append(big, (uint8_t)(i + i / PAGE)));
    assert(buffer_finish(big, true));
    uint8_t byte;
    for (size_t i = 0; i < POOL_BYTES - PAGE; ++i)
        assert(buffer_read(big, i, &byte) && byte == (uint8_t)(i + i / PAGE));
    assert(!buffer_read(big, POOL_BYTES - PAGE, &byte));
    assert(buffer_finish(keep, true) && buffer_read(keep, 0, &byte) && byte == 0xee);
    assert(!buffer_drop(big) && !buffer_drop(keep));

    buffer_id ids[BUFFER_COUNT];
    for (unsigned i = 0; i < BUFFER_COUNT; ++i) {
        char name[NAME_LIMIT + 1];
        snprintf(name, sizeof name, "B_%u", i);
        assert(!buffer_create(name, "1"));
        ids[i] = buffer_find(name);
    }
    assert(buffer_create("EXTRA", "1") && buffer_free_bytes() == POOL_BYTES - BUFFER_COUNT*PAGE);
    for (unsigned i = 0; i < BUFFER_COUNT; ++i) assert(!buffer_drop(ids[i]));
    assert(buffer_free_bytes() == POOL_BYTES);
    assert(!buffer_create("ALL", "2m") && !buffer_free_bytes());
    assert(!buffer_drop(buffer_find("ALL")) && buffer_free_bytes() == POOL_BYTES);
}

static void hand_entry(void) {
    assert(!buffer_create("TEST", "5"));
    buffer_id id = buffer_find("TEST");
    size_t free = buffer_free_bytes();
    const char *bad[] = {"", "   ", "0 0", "48 31 c", "48 31 cz", "- 00", "00 -", "00 48 31 C0 ff 01"};
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i) {
        assert(put_hex(id, bad[i]));
        struct buffer_info info;
        uint8_t byte;
        assert(buffer_describe(0, &info) && info.state == EMPTY && !info.length);
        assert(info.id == id && !strcmp(info.name, "TEST") && !buffer_read(id, 0, &byte));
        assert(buffer_free_bytes() == free);
    }
    assert(!put_hex(id, "  00 4831  c0 FF  "));
    assert(put_hex(id, "aa bb"));
    const uint8_t expected[] = {0, 0x48, 0x31, 0xc0, 0xff};
    for (unsigned i = 0; i < sizeof expected; ++i) {
        uint8_t byte;
        assert(buffer_read(id, i, &byte) && byte == expected[i]);
    }
    assert(!buffer_drop(id) && !buffer_create("TEST", "1"));
    id = buffer_find("TEST");
    assert(!buffer_begin(id, 0) && put_hex(id, "00") && buffer_cancel_begin(id));
    size_t length;
    assert(!put_hex(id, " - ") && !buffer_export(id, false, &length) && !length);
    assert(!buffer_drop(id));
}

static void placement(void) {
    alignas(PAGE) static uint8_t page[PAGE], before[PAGE];
    uintptr_t base = (uintptr_t)page;
    size_t bytes;
    assert(!buffer_create("RAW", "8K"));
    buffer_id id = buffer_find("RAW");
    assert(!buffer_begin(id, 2));
    assert(buffer_append(id, 0x12) && buffer_append(id, 0xfe));
    assert(buffer_place(id, page, base, &bytes)); // Busy source.
    assert(buffer_finish(id, true));
    memset(page, 0xab, PAGE);
    memcpy(before, page, PAGE);
    uintptr_t bad[] = {0, base - 1, base + PAGE - 1, base + PAGE, UINTPTR_MAX};
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i) {
        assert(buffer_place(id, page, bad[i], &bytes));
        assert(!memcmp(page, before, PAGE));
    }
    assert(!buffer_place(id, page, base + PAGE - 2, &bytes) && bytes == 2);
    assert(!buffer_drop(id));
    assert(!memcmp(page, before, PAGE - 2) && page[PAGE - 2] == 0x12 && page[PAGE - 1] == 0xfe);
}

int main(void) {
    placement();
    hand_entry();
    creation();
    lifetime();
    reuse();
    puts("Buffer accounting, bounds, completion, page reuse and stale ID checks passed");
}
