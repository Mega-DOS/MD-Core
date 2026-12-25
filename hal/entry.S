// hal/entry.S  |  Enter C from a processor interrupt and install our descriptors.
//
// An interrupt can arrive with live values in any scratch register.
// Preserve them across the call into C. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

.text
.globl load_descriptors
load_descriptors:
    // RCX and RDX point to the two packed {limit, base} records built in
    // protection.c. LGDT changes the table but leaves the old code selector
    // cached. A far return loads both a new instruction address and CS.
    lgdt (%rcx)
    pushq $8                          // GDT slot 1, kernel code
    lea .Lreload(%rip), %rax
    push %rax
    lretq                             // pop .Lreload into RIP and 8 into CS
.Lreload:
    mov $16, %eax                     // GDT slot 2, kernel data
    mov %ax, %ss
    mov %ax, %ds
    mov %ax, %es
    mov $24, %eax                     // GDT slots 3 and 4 describe the TSS
    ltr %ax                           // make the emergency stack pointers live
    lidt (%rdx)                       // install the interrupt descriptor table
    ret

.globl fault_entry
fault_entry:
    // The CPU has already selected a fresh stack. Some exceptions push an
    // error code and some do not. We never resume here, so round down for
    // a C call instead of trying to unwind either kind of processor frame.
    cld
    and $-16, %rsp
    sub $32, %rsp
    lea .Lfault(%rip), %rcx
    call stop
    ud2
.Lfault:
    .asciz "processor exception"

.globl irq_entry
irq_entry:
    // The interrupt gate clears IF. Hardware aligned the stack and pushed
    // SS, RSP, RFLAGS, CS and RIP (40 bytes). Save the seven x64 volatile
    // integer registers too. 40 + 56 = 96, aligned for the C call after
    // reserving another 32 bytes. The build forbids vector registers.
    push %rax
    push %rcx
    push %rdx
    push %r8
    push %r9
    push %r10
    push %r11
    sub $32, %rsp
    cld
    call console_interrupt            // IRQ1 or IRQ4 woke the idle loop
    add $32, %rsp
    pop %r11
    pop %r10
    pop %r9
    pop %r8
    pop %rdx
    pop %rcx
    pop %rax
    // An ordinary RET only pops RIP. IRETQ also restores the saved flags,
    // segment selectors and stack, resuming the interrupted idle wait.
    iretq

.globl spurious_entry
spurious_entry:
    // The local APIC's spurious vector has no interrupt to acknowledge.
    iretq
