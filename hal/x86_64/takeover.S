// hal/x86_64/takeover.S  |  Enter the native kernel after UEFI exit.
//
// The x64 loader passes a handoff record, length and aligned stack top.
// No more firmware calls are safe. See ../../boot/docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

.text
.globl enter
enter:
    // The old stack still holds our return address. Deliberately abandon it.
    cli                               // mask ordinary interrupts during takeover
    cld                               // string instructions advance as C expects
    mov %r8, %rsp                     // third argument = aligned top of fresh stack
    sub $32, %rsp                     // four eight-byte home slots for the callee
    call kernel_entry                 // RCX = handoff address, RDX = byte length
    ud2                               // trap if the kernel ever returns
