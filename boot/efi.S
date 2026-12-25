// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
// Named x64 EFI tail adapters. The caller already provides the argument
// registers, home space and any stack arguments. No callback registration.
.text
.globl firmware_locate
firmware_locate:
    mov boot_services(%rip), %rax
    jmp *184(%rax)                    // LocateDevicePath

.globl firmware_read
firmware_read:
    jmp *24(%rcx)                     // EFI_BLOCK_IO_PROTOCOL.ReadBlocks

.globl firmware_protocol
firmware_protocol:
    mov boot_services(%rip), %rax
    jmp *152(%rax)                    // HandleProtocol

.globl firmware_variable
firmware_variable:
    mov runtime_services(%rip), %rax
    jmp *72(%rax)                     // GetVariable

.globl firmware_map
firmware_map:
    mov boot_services(%rip), %rax
    jmp *56(%rax)                     // GetMemoryMap

.globl firmware_exit
firmware_exit:
    mov boot_services(%rip), %rax
    jmp *232(%rax)                    // ExitBootServices

.globl enter
enter:
    cli
    cld
    mov %r8, %rsp                     // one-way switch, RCX and RDX intact
    sub $32, %rsp
    call kernel_entry
    ud2
