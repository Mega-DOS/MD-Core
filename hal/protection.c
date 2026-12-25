// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
#include "hal.h"
#include "x86.h"

struct __attribute__((packed)) descriptor { uint16_t limit; uint64_t address; };
struct gate {
    uint16_t low, selector, flags, middle;
    uint32_t high, reserved;
};
static_assert(sizeof(struct gate) == 16);
static struct gate idt[256];
static uint64_t gdt[5] = {0, 0x00af9b000000ffff, 0x00cf93000000ffff};
static uint8_t tss[104];
static struct stack emergency, double_fault, nmi;
void load_descriptors(const struct descriptor *, const struct descriptor *);
void fault_entry(void);
void irq_entry(void);
void spurious_entry(void);

static void vector(unsigned number, uintptr_t address, unsigned ist) {
    struct gate *gate = &idt[number];
    gate->low = address;
    gate->selector = 8;
    gate->flags = 0x8e00 | ist;
    gate->middle = address >> 16;
    gate->high = address >> 32;
}

static void ist(unsigned index, struct stack *stack) {
    uint64_t top = (uintptr_t)(stack->data + STACK_BYTES);
    __builtin_memcpy(tss + 36 + 8 * (index - 1), &top, 8);
}

void install_exceptions(void) {
    ist(1, &emergency);
    ist(2, &double_fault);
    ist(3, &nmi);
    tss[102] = sizeof tss; // I/O bitmap beyond segment limit
    uintptr_t base = (uintptr_t)tss;
    gdt[3] = 103 | ((base & 0xffffff) << 16) | (0x89ULL << 40)
             | ((base & 0xff000000) << 32);
    gdt[4] = base >> 32;
    for (int i = 0; i < 256; ++i)
        vector(i, (uintptr_t)fault_entry, i == 8 ? 2 : i == 2 ? 3 : 1);
    vector(SERIAL_VECTOR, (uintptr_t)irq_entry, 0);
    vector(255, (uintptr_t)spurious_entry, 0);
    const struct descriptor gdtr = {sizeof gdt - 1, (uintptr_t)gdt};
    const struct descriptor idtr = {sizeof idt - 1, (uintptr_t)idt};
    load_descriptors(&gdtr, &idtr);
}

enum { PRESENT = 1, WRITE = 2, DEVICE = 24, TABLES = 8 };
static const uint64_t NX = 1ULL << 63;
alignas(PAGE) static uint64_t tables[TABLES][512];
static unsigned used = 1;

static void map(uintptr_t address, uint64_t flags) {
    uint64_t *table = tables[0];
    for (int shift = 39; shift >= 21; shift -= 9) {
        uint64_t *slot = table + ((address >> shift) & 511);
        if (!*slot) {
            if (used == TABLES) stop("out of page tables");
            *slot = (uintptr_t)tables[used++] | PRESENT | WRITE;
        }
        table = (uint64_t *)(*slot & ~(uint64_t)(PAGE - 1));
    }
    uint64_t *page = table + ((address >> 12) & 511);
    if (*page || (address & (PAGE - 1))) stop("page overlap");
    *page = address | PRESENT | flags;
}

static uint32_t field(const uint8_t *p) {
    uint32_t value;
    __builtin_memcpy(&value, p, sizeof value);
    return value;
}

static bool guard(uintptr_t address) {
    return address == (uintptr_t)&bootstrap || address == (uintptr_t)&emergency
        || address == (uintptr_t)&double_fault || address == (uintptr_t)&nmi;
}

extern const uint8_t __ImageBase[];
void protect_image(const struct handoff *boot, struct machine *state) {
    // Only the trusted, linked EFI image. Do not accept external modules.
    if (boot->image != (uintptr_t)__ImageBase || boot->image < PAGE
        || boot->image >= RAM_BYTES || boot->image_bytes < PAGE
        || boot->image_bytes > RAM_BYTES - boot->image) stop("image placement");
    unsigned offset = field(__ImageBase + 60);
    if (offset > PAGE - 264) stop("PE offset");
    const uint8_t *pe = __ImageBase + offset;
    unsigned count = field(pe + 4) >> 16;
    if (field(pe) != 0x4550 || (field(pe + 20) & 65535) != 240
        || field(pe + 80) != boot->image_bytes || count > (PAGE - offset - 264) / 40)
        stop("PE header");
    map(boot->image, NX);
    for (unsigned i = 0; i < count; ++i) {
        const uint8_t *section = pe + 264 + 40 * i;
        unsigned start = field(section + 12), size = field(section + 8);
        unsigned bits = field(section + 36);
        bool execute = bits & 0x20000000, write = bits & 0x80000000;
        if ((execute && write) || start >= boot->image_bytes
            || size > boot->image_bytes - start) stop("PE section");
        for (unsigned j = 0; j < size; j += PAGE) {
            uintptr_t page = boot->image + start + j;
            if (!guard(page)) map(page, (execute ? 0 : NX) | (write ? WRITE : 0));
        }
    }
    map(IO_APIC, NX | WRITE | DEVICE);
    map(LOCAL_APIC, NX | WRITE | DEVICE);
    state->tables = used;
    state->cr3 = (uintptr_t)tables;
    // Nehalem, 4 levels. Flush inherited global translations, enforce NX
    // and supervisor write protection before using the new mappings.
    __asm__ volatile(
        "mov $0xc0000080, %%ecx; rdmsr; bts $11, %%eax; wrmsr;"
        "mov %%cr0, %%rax; bts $16, %%rax; mov %%rax, %%cr0;"
        "mov %%cr4, %%rax; btr $7, %%rax; mov %%rax, %%cr4;"
        "mov %0, %%cr3"
        :: "r"(state->cr3) : "rax", "rcx", "rdx", "cc", "memory");
}

void read_registers(struct registers *regs) {
    __asm__ volatile("mov %%cr0,%0; mov %%cr3,%1; mov %%cr4,%2; mov %%rsp,%3; mov %%cs,%4"
                     : "=r"(regs->cr0), "=r"(regs->cr3), "=r"(regs->cr4),
                       "=r"(regs->rsp), "=r"(regs->cs));
}
