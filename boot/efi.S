// boot/efi.S  |  Bridge C calls to UEFI and switch to the kernel stack.
//
// The jump stubs borrow their caller's return address. Only enter changes
// stacks. Follow one call in docs/README.md before changing an offset.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

// AT&T syntax uses source, destination. A percent sign names a register,
// a dollar sign introduces a constant and parentheses access memory.
// .text selects executable code. .globl makes a label visible to the
// linker so a C call can name it. The label itself emits no instruction.
//
// Clang uses RCX, RDX, R8 and R9 for up to four arguments. Extra arguments
// go on the stack. A tail jump to the service leaves that layout intact.
// The firmware's RET goes straight back to C with its status in RAX.
.text
.globl firmware_locate
firmware_locate:
    // RDX points to the disk path pointer. Find its handle. RIP-relative
    // addressing finds our global even if OVMF relocated the image.
    mov boot_services(%rip), %rax
    jmp *184(%rax)                    // LocateDevicePath

.globl firmware_read
firmware_read:
    // This service belongs to a disk instance. RCX already points to its
    // protocol table. ReadBlocks follows Revision, Media and Reset (3 x 8).
    jmp *24(%rcx)                     // EFI_BLOCK_IO_PROTOCOL.ReadBlocks

.globl firmware_protocol
firmware_protocol:
    // HandleProtocol asks a handle for one particular interface by GUID.
    mov boot_services(%rip), %rax
    jmp *152(%rax)                    // HandleProtocol

.globl firmware_locate_protocol
firmware_locate_protocol:
    // This EFI call asks for the first matching protocol on any handle.
    // RCX = protocol GUID, RDX = null search key, R8 = output pointer.
    // LocateProtocol follows the 24-byte header and 37 eight-byte slots.
    mov boot_services(%rip), %rax
    jmp *320(%rax)                    // LocateProtocol

.globl firmware_variable
firmware_variable:
    // GetVariable lives in a different table. We only use it for BootCurrent
    // while firmware still owns the machine.
    mov runtime_services(%rip), %rax
    jmp *72(%rax)                     // GetVariable

.globl firmware_map
firmware_map:
    // The fifth argument (where to put the descriptor version) is on the
    // caller's stack. Another CALL here would shift it by eight bytes.
    mov boot_services(%rip), %rax
    jmp *56(%rax)                     // GetMemoryMap

.globl firmware_exit
firmware_exit:
    // The C caller put the image handle in RCX and the map key in RDX.
    // Load the table pointer into RAX, then fetch a function pointer from
    // byte offset 232. The star means "jump through that pointer".
    mov boot_services(%rip), %rax
    jmp *232(%rax)                    // ExitBootServices

.globl enter
enter:
    // Success changed the rules. No more calls through the tables above.
    // The old stack still holds our return address. Deliberately abandon it.
    cli                               // mask ordinary interrupts during takeover
    cld                               // string instructions advance as C expects
    mov %r8, %rsp                     // third argument = aligned top of fresh stack
    sub $32, %rsp                     // four eight-byte home slots for the callee
    call kernel_entry                 // RCX = handoff address, RDX = byte length
    ud2                               // trap if the kernel ever returns
