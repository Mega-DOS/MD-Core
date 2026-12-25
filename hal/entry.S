// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
.text
.globl load_descriptors
load_descriptors:
    lgdt (%rcx)
    pushq $8
    lea .Lreload(%rip), %rax
    push %rax
    lretq
.Lreload:
    mov $16, %eax
    mov %ax, %ss
    mov %ax, %ds
    mov %ax, %es
    mov $24, %eax
    ltr %ax
    lidt (%rdx)
    ret

.globl fault_entry
fault_entry:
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
    // Interrupt gate, IF clear, 16-byte hardware alignment then 5 qwords.
    push %rax
    push %rcx
    push %rdx
    push %r8
    push %r9
    push %r10
    push %r11
    sub $32, %rsp
    cld
    call serial_interrupt
    add $32, %rsp
    pop %r11
    pop %r10
    pop %r9
    pop %r8
    pop %rdx
    pop %rcx
    pop %rax
    iretq

.globl spurious_entry
spurious_entry:
    iretq
