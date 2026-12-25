// hal/protection.c  |  Give the CPU a safe way to take a fault and a smaller memory map.
//
// First prepare the entry points under the firmware map. Then make the
// same code and stacks reachable under our own map. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "hal.h"
#include "x86.h"

// The CPU expects a two-byte limit followed immediately by an eight-byte
// address. Suppress the padding a C compiler normally inserts between them.
struct __attribute__((packed)) descriptor { uint16_t limit; uint64_t address; };
struct gate {
    uint16_t low, selector, flags, middle;
    uint32_t high, reserved;
};
static_assert(sizeof(struct gate) == 16);
// The interrupt descriptor table (IDT) maps a vector number to an entry
// point. The global descriptor table (GDT) names the code, data and task
// state segments. Its first slot is deliberately unusable.
static struct gate idt[256];
static uint64_t gdt[5] = {0, 0x00af9b000000ffff, 0x00cf93000000ffff};
static uint8_t tss[104];
static struct stack emergency, double_fault, nmi;
void load_descriptors(const struct descriptor *, const struct descriptor *);
void fault_entry(void);
void irq_entry(void);
void spurious_entry(void);

static void vector(unsigned number, uintptr_t address, unsigned ist) {
    // The hardware format splits the handler address into 16, 16 and 32
    // bits. Selector 8 means GDT slot 1. 0x8e selects a present ring-0
    // interrupt gate. Its low three bits select a stack (zero keeps ours
    // for these same-privilege interrupts).
    struct gate *gate = &idt[number];
    gate->low = address;
    gate->selector = 8;
    gate->flags = 0x8e00 | ist;
    gate->middle = address >> 16;
    gate->high = address >> 32;
}

static void ist(unsigned index, struct stack *stack) {
    uint64_t top = (uintptr_t)(stack->data + STACK_BYTES);
    // The task state segment (TSS) holds the interrupt stack table (IST).
    // Its first 64-bit stack pointer starts at the unaligned byte offset 36.
    // Copy the bytes directly so C never assumes natural pointer alignment.
    __builtin_memcpy(tss + 36 + 8 * (index - 1), &top, 8);
}

void install_exceptions(void) {
    ist(1, &emergency);
    ist(2, &double_fault);
    ist(3, &nmi);
    tss[102] = sizeof tss; // I/O bitmap beyond segment limit
    uintptr_t base = (uintptr_t)tss;
    // A 64-bit TSS descriptor occupies two GDT slots. Encode the inclusive
    // limit (104 - 1), the split base address and the available-TSS type.
    gdt[3] = 103 | ((base & 0xffffff) << 16) | (0x89ULL << 40)
             | ((base & 0xff000000) << 32);
    gdt[4] = base >> 32;
    // Any unexpected vector is fatal. Give double fault (8) and NMI (2)
    // separate stacks so either can arrive during a fault on stack 1.
    for (int i = 0; i < 256; ++i)
        vector(i, (uintptr_t)fault_entry, i == 8 ? 2 : i == 2 ? 3 : 1);
    // Both console interrupts wake the same polling loop. The handler
    // acknowledges the APIC, then the loop checks both device registers.
    vector(KEYBOARD_VECTOR, (uintptr_t)irq_entry, 0);
    vector(SERIAL_VECTOR, (uintptr_t)irq_entry, 0);
    vector(255, (uintptr_t)spurious_entry, 0);
    const struct descriptor gdtr = {sizeof gdt - 1, (uintptr_t)gdt};
    const struct descriptor idtr = {sizeof idt - 1, (uintptr_t)idt};
    load_descriptors(&gdtr, &idtr);
}

// One table fits a page (512 eight-byte slots). DEVICE combines the
// write-through and cache-disable bits for device memory.
// No entry sets the user bit. NX means data cannot be executed.
// One root, one directory pointer table, two directories for RAM and
// APICs, then two APIC leaf tables. Each leaf covers 2 MiB. The image
// with the buffer pool is under 4 MiB but can straddle THREE leaves
// after relocation. The aligned VGA window needs one more directory.
enum { PRESENT = 1, WRITE = 2, DEVICE = 24,
       TABLES = 6 + 3 + 1 + VGA_BYTES / (512 * PAGE) };
static const uint64_t NX = 1ULL << 63;
alignas(PAGE) static uint64_t tables[TABLES][512];
static unsigned used = 1;

static void map(uintptr_t address, uint64_t flags) {
    // Identity mapping keeps a virtual address equal to its physical one.
    // Walk three sets of nine bits to find or allocate the leaf table.
    // One more set selects the frame. Bits 0..11 are the byte offset.
    uint64_t *table = tables[0];
    for (int shift = 39; shift >= 21; shift -= 9) {
        uint64_t *slot = table + ((address >> shift) & 511);
        if (!*slot) {
            if (used == TABLES) stop("out of page tables");
            *slot = (uintptr_t)tables[used++] | PRESENT | WRITE;
        }
        // Remove the low permission bits before treating a slot as an
        // address. Every table is page-aligned and reachable under OVMF.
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
    // At byte 60 the DOS header points to the PE signature. Our linker
    // emits 4 signature bytes + 20 COFF bytes + 240 PE32+ optional-header
    // bytes, then 40 bytes per section. Require all headers in page zero
    // of the image before trusting section offsets.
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
        // VirtualAddress is relative to the load base. VirtualSize covers
        // zero-initialized storage too, including the kernel's stacks.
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

    // Two pages deliver interrupts. The optional screen gets only the
    // pages through its last visible pixel, even if the BAR is larger.
    // NVMe has already stopped. Its register page disappears at MOV CR3.
    map(IO_APIC, NX | WRITE | DEVICE);
    map(LOCAL_APIC, NX | WRITE | DEVICE);
    size_t span = video_span(&boot->video, state);
    if (span) {
        const struct video_mode *v = &boot->video;
        for (size_t i = 0; i < span; i += PAGE)
            map(v->base + i, NX | WRITE | DEVICE);
        state->screen.pixels = (volatile uint32_t *)v->base;
        state->screen.width = v->width;
        state->screen.height = v->height;
        state->screen.stride = v->stride;
        state->screen.red_first = v->format == 0;
    }
    state->tables = used;
    state->cr3 = (uintptr_t)tables;

    // Four operations, in order, on the pinned Nehalem CPU. BTS sets one
    // bit and BTR clears one. RDMSR/WRMSR read and write the special
    // register selected by ECX. The final "memory" clobber keeps the
    // compiler from moving table writes past the switch.
    __asm__ volatile(
        // Enable NX page bits in the extended feature register (EFER).
        "mov $0xc0000080, %%ecx; rdmsr; bts $11, %%eax; wrmsr;"
        // CR0.WP makes even kernel writes obey read-only page permissions.
        "mov %%cr0, %%rax; bts $16, %%rax; mov %%rax, %%cr0;"
        // Clear CR4.PGE so global translations cannot survive the switch.
        "mov %%cr4, %%rax; btr $7, %%rax; mov %%rax, %%cr4;"
        // Install the new root. Even the next instruction must be mapped.
        "mov %0, %%cr3"
        :: "r"(state->cr3) : "rax", "rcx", "rdx", "cc", "memory");
}

void read_registers(struct registers *regs) {
    __asm__ volatile("mov %%cr0,%0; mov %%cr3,%1; mov %%cr4,%2; mov %%rsp,%3; mov %%cs,%4"
                     : "=r"(regs->cr0), "=r"(regs->cr3), "=r"(regs->cr4),
                       "=r"(regs->rsp), "=r"(regs->cs));
}
