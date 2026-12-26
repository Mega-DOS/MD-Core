// hal/protection.c  |  Give the CPU a safe way to take a fault and a smaller memory map.
//
// First prepare the entry points under the firmware map. Then make the
// same code and stacks reachable under our own map. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "user.h"
#include "dma.h"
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
static uint64_t gdt[7] = {0, 0x00af9b000000ffff, 0x00cf93000000ffff};
static uint8_t tss[104];
static struct stack emergency, double_fault, nmi, privilege;
void exit_entry(void);
void stream_entry(void);
void timer_entry(void);
void trap0(void);
void trap1(void);
void trap3(void);
void trap4(void);
void trap5(void);
void trap6(void);
void trap7(void);
void trap10(void);
void trap11(void);
void trap12(void);
void trap13(void);
void trap14(void);
void trap16(void);
void trap17(void);
void trap19(void);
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
    // GDT slots 5 and 6 hold user data and 64-bit code. Setting DPL
    // to three makes 0x2b and 0x33 valid selectors for an IRETQ to user.
    gdt[5] = 0x00cff3000000ffff;
    gdt[6] = 0x00affb000000ffff;
    // TSS offset 4 is the stack pointer used when CPL changes to zero.
    uintptr_t rsp0 = (uintptr_t)(privilege.data + STACK_BYTES);
    __builtin_memcpy(tss + 4, &rsp0, sizeof rsp0);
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
    // Exceptions recover only when CS proves the CPU was in ring 3.
    // Keep NMI, double fault and machine check on the fatal path.
    vector(0, (uintptr_t)trap0, 1);
    vector(1, (uintptr_t)trap1, 1);
    vector(3, (uintptr_t)trap3, 1);
    vector(4, (uintptr_t)trap4, 1);
    vector(5, (uintptr_t)trap5, 1);
    vector(6, (uintptr_t)trap6, 1);
    vector(7, (uintptr_t)trap7, 1);
    vector(10, (uintptr_t)trap10, 1);
    vector(11, (uintptr_t)trap11, 1);
    vector(12, (uintptr_t)trap12, 1);
    vector(13, (uintptr_t)trap13, 1);
    vector(14, (uintptr_t)trap14, 1);
    vector(16, (uintptr_t)trap16, 1);
    vector(17, (uintptr_t)trap17, 1);
    vector(19, (uintptr_t)trap19, 1);
    vector(USER_TIMER, (uintptr_t)timer_entry, 0);
    vector(USER_EXIT, (uintptr_t)exit_entry, 0);
    vector(USER_STREAM, (uintptr_t)stream_entry, 0);
    // DPL 3 allows software INT only for exit and the returning stream call.
    idt[USER_EXIT].flags |= 0x6000;
    idt[USER_STREAM].flags |= 0x6000;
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
    return address == (uintptr_t)&privilege || address == (uintptr_t)&bootstrap || address == (uintptr_t)&emergency
        || address == (uintptr_t)&double_fault || address == (uintptr_t)&nmi;
}

extern const uint8_t __ImageBase[];
void protect_image(const struct handoff *boot, struct machine *state) {
    // CPUID extended leaf 1, EDX bit 20 advertises execute-disable.
    // Check before installing any NX entries. An unsupported bit in a
    // live table can itself fault while the CPU fetches the fault handler.
    uint32_t features;
    __asm__ volatile("cpuid" : "=d"(features) : "a"(0x80000001u) : "rbx", "rcx");
    if (!(features & (1u << 20))) stop("NX unavailable");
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

// A second CR3 shares the supervisor-only subtrees. The one new branch
// covers 1..2 GiB. Q35 RAM, VGA and the APICs lie outside that interval.
struct cpu_frame user_cpu;
alignas(PAGE) uint8_t user_code[PAGE];
alignas(PAGE) static uint64_t process_root[512], pointers[512], directory[512], pages[512];
static uint64_t *code_alias;
static const uint64_t USER = 4;

bool user_ready(const struct machine *state) {
    struct registers r;
    read_registers(&r);
    uint32_t efer;
    __asm__ volatile("rdmsr" : "=a"(efer) : "c"(0xc0000080) : "rdx");
    return r.cr3 == (uintptr_t)tables && r.cr3 == state->cr3
        && (r.cr0 & (1 << 16)) && (efer & (1 << 11))
        && state->dma.root && state->dma.revoked.address == state->dma.answer
        && state->dma.answer && !(state->pci_after & 4);
}

static void switch_root(uintptr_t root) {
    __asm__ volatile("mov %0, %%cr3" :: "r"(root) : "memory");
}

void user_map(const struct machine *state, const void *record, uintptr_t stack) {
    if (!user_ready(state)) stop("user protection changed");
    uint64_t *kernel = (uint64_t *)(tables[0][0] & ~4095ULL);
    if (kernel[1]) stop("user window occupied");
    for (unsigned i = 0; i < 512; ++i) pointers[i] = kernel[i];
    // Non-leaf U/S bits permit a walk, each leaf still decides access.
    process_root[0] = (uintptr_t)pointers | USER | WRITE | PRESENT;
    pointers[1] = (uintptr_t)directory | USER | WRITE | PRESENT;
    directory[0] = (uintptr_t)pages | USER | WRITE | PRESENT;
    pages[1] = (uintptr_t)user_code | USER | PRESENT;
    pages[3] = (uintptr_t)record | USER | PRESENT | NX;
    // Index 4 is the unmapped guard immediately below the stack.
    pages[5] = stack | USER | PRESENT | WRITE | NX;

    // Make the writable loading alias read-only while the RX page is live.
    uintptr_t code = (uintptr_t)user_code;
    uint64_t *dir = (uint64_t *)(kernel[0] & ~4095ULL);
    uint64_t *pt = (uint64_t *)(dir[code >> 21] & ~4095ULL);
    code_alias = pt + ((code >> 12) & 511);
    *code_alias &= ~WRITE;

    // No library, inherited fast system-call entry or lazy vector owner.
    // CR0.TS makes floating-point and SIMD instructions trap. Keep IOPL
    // zero in the user flags. SYSENTER_CS is zero and EFER.SCE is clear.
    __asm__ volatile(
        "xor %%eax, %%eax; xor %%edx, %%edx; mov $0x174, %%ecx; wrmsr;"
        "lldt %%ax; mov %%ax, %%fs; mov %%ax, %%gs;"
        "mov $0xc0000080, %%ecx; rdmsr; btr $0, %%eax; wrmsr;"
        "mov %%cr0, %%rax; bts $3, %%rax; mov %%rax, %%cr0"
        ::: "rax", "rcx", "rdx", "memory", "cc");
    switch_root((uintptr_t)process_root);
}

void user_slice(void) {
    volatile uint32_t *apic = (volatile uint32_t *)LOCAL_APIC;
    // Divide by 16 (encoding 3). Only the initial count starts this
    // one-shot timer. No wall-clock promise, just a bounded turn on Q35.
    apic[0x3e0 / 4] = 3;
    apic[0x320 / 4] = USER_TIMER;
    apic[0x380 / 4] = 250000;
    user_enter();
    // Mask and cancel before examining the saved frame. An exit or
    // fault doesn't own a timer IRQ and must never acknowledge one.
    apic[0x320 / 4] = USER_TIMER | (1u << 16);
    apic[0x380 / 4] = 0;
    if (user_cpu.vector == USER_TIMER) apic[0xb0 / 4] = 0;
}

void user_unmap(void) {
    // Return to the original CR3 before allowing writes to the old code.
    switch_root((uintptr_t)tables);
    *code_alias |= WRITE;
    __asm__ volatile("invlpg (%0)" :: "r"(user_code) : "memory");
    pages[1] = pages[3] = pages[5] = 0;
}

// The timer, driver and kernel can all need their own view of a device.
// Create the supervisor view only during the active driver lifetime.
// Q35 puts BAR0 in its own 1 GiB window. VT-d fits beside the I/O APIC.
alignas(PAGE) static uint64_t bar_dir[512], bar_pt[512], driver_pt[512];

static void device_window(const struct machine *state, bool open) {
    uintptr_t base = state->nvme_bar;
    if (base != 0x800000000ULL) stop("driver BAR placement");
    uint64_t *pdpt = (uint64_t *)(tables[0][0] & ~4095ULL);
    uint64_t *io = (uint64_t *)(pdpt[3] & ~4095ULL);
    uint64_t *pt = (uint64_t *)(io[IO_APIC >> 21 & 511] & ~4095ULL);
    const uintptr_t unit = 0xfed90000;
    uint64_t *vtd = pt + ((unit >> 12) & 511);
    if (open) {
        if (*vtd || pdpt[base >> 30]) stop("driver mapping conflict");
        bar_dir[0] = (uintptr_t)bar_pt | PRESENT | WRITE;
        for (unsigned i = 0; i < 2; ++i)
            bar_pt[i] = (base + i * PAGE) | PRESENT | WRITE | DEVICE | NX;
        pdpt[base >> 30] = (uintptr_t)bar_dir | PRESENT | WRITE;
        *vtd = unit | PRESENT | WRITE | DEVICE | NX;
    } else {
        *vtd = 0;
        pdpt[base >> 30] = 0;
    }
    switch_root(state->cr3);
}

void driver_bind(const struct machine *state, uintptr_t report, bool io) {
    uintptr_t frames[5];
    device_window(state, true);
    driver_dma_start(state, frames, io);
    // The first two BAR pages expose registers and doorbells. The next
    // physical pages contain MSI-X state and have no user mapping.
    for (unsigned i = 0; i < 2; ++i) driver_pt[i] = bar_pt[i] | USER;
    for (unsigned i = 0; i < 5; ++i) {
        // A missing frame denotes a hole in both address spaces.
        if (!frames[i]) continue;
        // The CPU only writes submissions. It reads completions and data.
        uint64_t rights = i == 0 || i == 2 ? WRITE : 0;
        driver_pt[i + 2] = frames[i] | USER | PRESENT | NX | rights;
    }
    driver_pt[7] = report | USER | PRESENT | WRITE | NX;
    directory[1] = (uintptr_t)driver_pt | USER | PRESENT | WRITE;
}

void driver_unbind(const struct machine *state) {
    // We're back on the kernel CR3. Disconnect the user window before
    // reset. DMA may still be running until driver_dma_stop returns.
    directory[1] = 0;
    for (unsigned i = 0; i < 8; ++i) driver_pt[i] = 0;
    driver_dma_stop(state);
    device_window(state, false);
}

[[noreturn]] void raw_enter(uintptr_t entry, uintptr_t stack_top);

[[noreturn]] void raw_handoff(const struct machine *state, uintptr_t page, uintptr_t entry) {
    if ((page & (PAGE - 1)) || entry - page >= PAGE) stop("GO entry");
    quiesce_console();
    struct registers r;
    read_registers(&r);
    // One CPU, no global translations (PGE) or tagged contexts (PCIDE).
    // The process window and driver aperture must already be detached.
    if (!user_ready(state) || (r.cr4 & ((1 << 7) | (1 << 17)))
        || pages[1] || pages[3] || pages[5] || directory[1]) stop("GO protection");
    device_window(state, true);
    quiesce_devices(state);
    device_window(state, false);

    // map() creates only supervisor identity mappings. Walk the existing
    // path without allocating. Only accessed/dirty bits may have changed.
    uint64_t *table = tables[0];
    for (int shift = 39; shift >= 21; shift -= 9) {
        uint64_t link = table[(page >> shift) & 511];
        if ((link & (NX | USER | 0x80 | PRESENT)) != PRESENT) stop("GO page table");
        table = (uint64_t *)(link & ~(uint64_t)(PAGE - 1));
    }
    volatile uint64_t *leaf = table + ((page >> 12) & 511);
    if ((*leaf & ~0x60ULL) != (page | NX | WRITE | PRESENT)) stop("GO scratch");

    // First publish read-only, still NX. Reload CR3 to retire every
    // cached writable translation before granting execute permission.
    // Flush again so the first fetch sees the new leaf.
    *leaf = page | NX | PRESENT;
    switch_root(state->cr3);
    *leaf = page | PRESENT;
    switch_root(state->cr3);
    raw_enter(entry, (uintptr_t)(bootstrap.data + STACK_BYTES));
}
