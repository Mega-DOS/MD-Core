// hal/x86_64/execution.c  |  Translate one ring 3 turn into a Process event.
//
// switch.S saves one integer frame. Only this CPU port knows how to
// prepare it and validate it before IRETQ. See ../docs/user.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "../user.h"
#include "diagnostics.h"
#include "driver_image.h"

void cpu_clear(void) {
    volatile uint8_t *bytes = (volatile uint8_t *)&user_cpu;
    for (size_t i = 0; i < sizeof user_cpu; ++i) bytes[i] = 0;
}

void cpu_prepare(unsigned entry, uint32_t record_bytes, bool driver) {
    cpu_clear();
    user_cpu.cs = USER_CS;
    user_cpu.ss = USER_SS;
    user_cpu.rip = USER_TEXT + entry;
    user_cpu.rsp = USER_TOP;
    user_cpu.flags = 0x202; // Fixed bit 1, IF on and no I/O privilege.
    user_cpu.rcx = USER_RECORD;
    user_cpu.rdx = record_bytes;
    // The C driver expects the stack alignment of an x64 CALL with four
    // argument slots and an eight-byte return slot. It exits via INT 80h.
    if (driver) user_cpu.rsp -= 40;
}

struct cpu_event cpu_step(void) {
    user_slice();
    if (user_cpu.vector == 14) {
        // Only a page fault sets CR2. Capture it before another fault
        // can replace it. Even a fault at address zero is meaningful.
        uintptr_t address;
        __asm__ volatile("mov %%cr2, %0" : "=r"(address) :: "memory");
        return (struct cpu_event){.reason = CPU_FAULT, .has_fault_address = true,
                                  .fault_address = address};
    }
    if (user_cpu.vector == USER_EXIT)
        return (struct cpu_event){.reason = CPU_EXIT, .status = user_cpu.rax};
    if (user_cpu.vector == USER_TIMER) return (struct cpu_event){.reason = CPU_PREEMPT};
    if (user_cpu.vector == USER_STREAM) {
        // INT 81h saves the next instruction. Keep all 64 bits of each
        // argument until Process has validated the request.
        return (struct cpu_event){.reason = CPU_CALL, .call = {
            .operation = user_cpu.rax, .handle = user_cpu.rcx,
            .bytes = user_cpu.rdx, .count = user_cpu.r8
        }};
    }
    return (struct cpu_event){.reason = CPU_FAULT};
}

void cpu_answer(uint64_t status, uint64_t transferred, uint64_t bytes) {
    // RAX still holds the operation. The original byte call preserves
    // R8 and returns only 0 or 1. Only reads replace the bytes in RDX.
    uint64_t operation = user_cpu.rax;
    if (operation == WRITE_BYTE) {
        user_cpu.rax = status != 0;
        return;
    }
    user_cpu.rax = status;
    user_cpu.r8 = operation == RAW_READ || operation == RAW_WRITE ? transferred : 0;
    if (operation == RAW_READ) user_cpu.rdx = bytes;
}

static bool user_selector(uint16_t selector) {
    // These are the only GDT slots a user can load into DS/ES/FS/GS.
    // The low two bits are the requested privilege level. Never allow
    // an LDT selector or a system descriptor into the kernel restore.
    unsigned slot = selector & ~3u;
    return !slot || slot == (USER_SS & ~3u) || slot == (USER_CS & ~3u);
}

bool cpu_safe(void) {
    // A user can move RSP anywhere. Do not feed an untrusted stack or
    // control frame to IRETQ in ring zero. Require IF, forbid NT and IOPL.
    return user_cpu.cs == USER_CS && user_cpu.ss == USER_SS
        && user_selector(user_cpu.ds) && user_selector(user_cpu.es)
        && user_selector(user_cpu.fs) && user_selector(user_cpu.gs)
        && user_cpu.rip >= USER_TEXT && user_cpu.rip < USER_TEXT + PAGE
        && user_cpu.rsp >= USER_STACK && user_cpu.rsp <= USER_TOP
        && (user_cpu.flags & 0x7200) == 0x200;
}

void cpu_snapshot(struct cpu_diagnostics *copy) {
    struct x64_diagnostics values = {
        .cs = user_cpu.cs, .rip = user_cpu.rip, .rsp = user_cpu.rsp,
        .rax = user_cpu.rax, .rbx = user_cpu.rbx, .rcx = user_cpu.rcx,
        .rdx = user_cpu.rdx, .flags = user_cpu.flags,
        .vector = user_cpu.vector, .error = user_cpu.error
    };
    __builtin_memcpy_inline(copy->bytes, &values, sizeof values);
}

unsigned cpu_stage_driver(void) {
    // The build links this driver separately for the user text address.
    static_assert(sizeof driver_code <= PAGE && DRIVER_ENTRY < sizeof driver_code);
    for (size_t i = 0; i < sizeof driver_code; ++i) user_code[i] = driver_code[i];
    return DRIVER_ENTRY;
}

void cpu_fixture(enum fixture test, uintptr_t scratch) {
    if (test == SPINNER) {
        // MOV EBX,marker / PUSH RBX / INC RAX / CMP byte [RSP-16],0
        // / JE back to INC / UD2. UD2 deliberately raises exception 6.
        static const uint8_t spin[] = {
            0xbb,0x78,0x56,0x34,0x12, 0x53, 0x48,0xff,0xc0,
            0x80,0x7c,0x24,0xf0,0, 0x74,0xf6, 0x0f,0x0b
        };
        __builtin_memcpy(user_code, spin, sizeof spin);
    } else if (test == DENIED) {
        // MOVABS RAX,scratch, then MOV byte [RAX],A5. This page is
        // writable by the monitor but has no user permission. If the
        // CPU ever allows that store, INT 80h makes the failure visible.
        static const uint8_t attempt[] = {
            0x48, 0xb8, 0,0,0,0,0,0,0,0, 0xc6, 0x00, 0xa5, 0xcd, 0x80
        };
        __builtin_memcpy(user_code, attempt, sizeof attempt);
        __builtin_memcpy(user_code + 2, &scratch, 8);
    } else {
        // MOV AX,CS followed by INT 80h. The process returns its own code
        // selector through RAX. The CPU records the selector independently.
        static const uint8_t simple[] = {0x66, 0x8c, 0xc8, 0xcd, 0x80};
        __builtin_memcpy(user_code, simple, sizeof simple);
    }
}

bool cpu_timer_progress(const uint8_t *stack, uint64_t *last) {
    // Only the INC, CMP and JE boundaries are in the running loop.
    // Expect a larger counter and the pushed marker on every tick.
    uint64_t marker;
    __builtin_memcpy(&marker, stack + PAGE - 8, sizeof marker);
    uint64_t ip = user_cpu.rip - USER_TEXT;
    if ((ip != 6 && ip != 9 && ip != 14) || user_cpu.rsp != USER_TOP - 8
        || user_cpu.rbx != 0x12345678 || marker != user_cpu.rbx || user_cpu.rax <= *last)
        return false;
    *last = user_cpu.rax;
    return true;
}

void cpu_finish_timer(uint8_t *stack) {
    // The PUSH moved RSP down by eight. Change [RSP-16] so CMP and JE
    // fall through to UD2 without disturbing any saved register or flags.
    stack[PAGE - 24] = 1;
}
