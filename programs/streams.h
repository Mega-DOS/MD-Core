// programs/streams.h  |  Use raw Stage 0 streams from a ring 3 program.
//
// Only an MDLP local handle crosses the trap. No pointers into the user's
// stack are passed to the kernel. See docs/README.md and monitor/docs/program.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#pragma once
#include <stddef.h>
#include <stdint.h>

struct grant {
    uint32_t role, handle, rights, flags;
};
struct launch {
    uint32_t magic;
    uint16_t version, header;
    uint32_t length, flags;
    uint64_t minimum, maximum;
    uint32_t grants, arguments;
    uint64_t reserved;
    struct grant stream[];
};
static_assert(sizeof(struct launch) == 48 && sizeof(struct grant) == 16);

struct streams {
    uint32_t input, output, diagnostics;
};

// The Stage 0 monitor passes only stream grants, no argument strings.
// Grant order is immaterial. Never interpret a role as a local handle.
static inline bool discover(const struct launch *record, size_t length, struct streams *out) {
    if (length < sizeof *record || record->magic != 0x504c444d || record->version != 1 ||
        record->header != sizeof *record || record->length != length || record->flags ||
        record->arguments || record->reserved || record->grants > 3 ||
        length != sizeof *record + record->grants * sizeof(struct grant)) return false;
    *out = (struct streams){};
    for (unsigned i = 0; i < record->grants; ++i) {
        const struct grant *g = &record->stream[i];
        uint32_t *slot;
        if (g->role == 1) slot = &out->input;
        else if (g->role == 2) slot = &out->output;
        else if (g->role == 3) slot = &out->diagnostics;
        else return false;
        bool input = g->role == 1;
        if (*slot || !g->handle || g->rights != (input ? 1u : 2u) ||
            g->flags != (input ? 0x00010100u : 0x00080100u)) return false;
        *slot = g->handle;
    }
    return true;
}

enum { RAW_WRITE = 2, RAW_READ = 3 };
enum { OK, INVALID, FULL, END };
struct transfer {
    uint64_t status, count, bytes;
};

// RDX carries up to eight octets, first byte in the least significant
// bits. R8 is the requested count on entry and confirmed count on return.
static inline struct transfer raw(uint64_t op, uint32_t handle, uint64_t bytes, uint64_t count) {
    register uint64_t amount __asm__("r8") = count;
    __asm__ volatile("int $0x81" : "+a"(op), "+d"(bytes), "+r"(amount) : "c"((uint64_t)handle));
    return (struct transfer){op, amount, bytes};
}
