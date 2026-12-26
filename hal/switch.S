// hal/switch.S  |  Exchange the caller's stack for one ring 3 context.
//
// One CPU, interrupts masked in the kernel. The only live return address
// is on the parked kernel stack. See docs/user.md and ../tools/build.py.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "board.h"

.bss
.p2align 3
parked:
    .quad 0

.text
.globl user_enter
user_enter:
    // Save the eight nonvolatile registers required by the x64 COFF
    // caller. User code must never inherit these kernel pointers.
    push %rbx
    push %rbp
    push %rsi
    push %rdi
    push %r12
    push %r13
    push %r14
    push %r15
    mov %rsp, parked(%rip)
    // Use the trusted register image as a pop sequence. IF stays clear
    // until IRETQ loads user RFLAGS, CS, SS and the user RSP.
    // IRETQ restores CS and SS only. Load the other four selectors
    // before returning. The kernel has checked the saved GDT slots.
    movw user_cpu+176(%rip), %ds
    movw user_cpu+178(%rip), %es
    movw user_cpu+180(%rip), %fs
    movw user_cpu+182(%rip), %gs
    lea user_cpu(%rip), %rsp
    pop %rax
    pop %rbx
    pop %rcx
    pop %rdx
    pop %rbp
    pop %rsi
    pop %rdi
    pop %r8
    pop %r9
    pop %r10
    pop %r11
    pop %r12
    pop %r13
    pop %r14
    pop %r15
    add $16, %rsp                    // skip vector and error
    iretq

// The CPU pushes an error word for TS, NP, SS, GP, PF and AC. For
// other exceptions insert zero so every frame has the same shape.
.globl trap0
trap0:
    pushq $0
    pushq $0
    jmp .Lcapture
.globl trap1
trap1:
    pushq $0
    pushq $1
    jmp .Lcapture
.globl trap3
trap3:
    pushq $0
    pushq $3
    jmp .Lcapture
.globl trap4
trap4:
    pushq $0
    pushq $4
    jmp .Lcapture
.globl trap5
trap5:
    pushq $0
    pushq $5
    jmp .Lcapture
.globl trap6
trap6:
    pushq $0
    pushq $6
    jmp .Lcapture
.globl trap7
trap7:
    pushq $0
    pushq $7
    jmp .Lcapture
.globl trap10
trap10:
    pushq $10
    jmp .Lcapture
.globl trap11
trap11:
    pushq $11
    jmp .Lcapture
.globl trap12
trap12:
    pushq $12
    jmp .Lcapture
.globl trap13
trap13:
    pushq $13
    jmp .Lcapture
.globl trap14
trap14:
    pushq $14
    jmp .Lcapture
.globl trap16
trap16:
    pushq $0
    pushq $16
    jmp .Lcapture
.globl trap17
trap17:
    pushq $17
    jmp .Lcapture
.globl trap19
trap19:
    pushq $0
    pushq $19
    jmp .Lcapture

// A just-expired timer may be pending when the next monitor wait
// enables interrupts. Acknowledge that stale tick on the kernel stack.
// The low two bits of saved CS (above RIP at RSP+8) distinguish a
// user task with a parked caller from a kernel wait. Before enabling
// interrupts the board maps the EOI register and publishes its address.
// Borrow RAX for that pointer only while its original value is saved.
.globl timer_entry
timer_entry:
    testb $3, 8(%rsp)
    jnz .Luser_tick
    push %rax
    mov apic_eoi(%rip), %rax
    movl $0, (%rax)
    pop %rax
    iretq
.Luser_tick:
    pushq $0
    pushq $TIMER_VECTOR
    jmp .Lcapture

// INT 81h saves the instruction after the call. Tag the same hardware
// frame as exit so Process can return status, data and count in the saved
// RAX, RDX and R8 slots before resuming there.
.globl stream_entry
stream_entry:
    pushq $0
    pushq $129
    jmp .Lcapture

.globl exit_entry
exit_entry:
    // INT 80h crosses privilege levels. The CPU fetched RSP0 from the
    // TSS and stacked SS, RSP, RFLAGS, CS and RIP. Supply a zero error.
    pushq $0
    pushq $128
.Lcapture:
    testb $3, 24(%rsp)               // Only a user trap can return to C.
    jz fault_entry
    push %r15
    push %r14
    push %r13
    push %r12
    push %r11
    push %r10
    push %r9
    push %r8
    push %rdi
    push %rsi
    push %rbp
    push %rdx
    push %rcx
    push %rbx
    push %rax
    // A user may leave the direction flag set. Copy exactly 22 words
    // from the hardware-selected kernel stack, never from user RSP.
    cld
    mov %rsp, %rsi
    lea user_cpu(%rip), %rdi
    mov $22, %ecx
    rep movsq
    // RDI now points past the copied frame, at byte 176. Save the
    // selectors before reinstating kernel segments. The pinned CPU
    // has no user FSGSBASE and our user segments all have base zero.
    movw %ds, 0(%rdi)
    movw %es, 2(%rdi)
    movw %fs, 4(%rdi)
    movw %gs, 6(%rdi)
    xor %eax, %eax
    mov %ax, %fs
    mov %ax, %gs
    mov $16, %eax
    mov %ax, %ss
    mov %ax, %ds
    mov %ax, %es
    mov parked(%rip), %rsp
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rdi
    pop %rsi
    pop %rbp
    pop %rbx
    ret
