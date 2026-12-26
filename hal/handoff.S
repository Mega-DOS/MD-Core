// hal/handoff.S  |  Last four instructions of the armed monitor.
//
// The x64 C call supplies the validated entry in RCX and the top of
// the retained bootstrap stack in RDX. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

.text
.globl raw_enter
raw_enter:
    cli              // Keep maskable interrupts off.
    cld              // String instructions advance toward higher addresses.
    mov %rdx, %rsp   // Abandon all C frames, including our return address.
    jmp *%rcx        // No stack traffic or monitor continuation.
