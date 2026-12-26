// hal/aarch64/takeover.S  |  Start native C after ExitBootServices succeeds.
//
// See ../../boot/docs/README.md. The loader has finished all firmware
// calls. Preserve the handoff address in X0 and its byte count in X1.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

.text
.globl enter
enter:
    // Mask debug, SError, IRQ and FIQ before abandoning the firmware
    // stack. This checkpoint never installs its own interrupt handlers.
    msr DAIFSet, #15
    // X2 is the aligned end of bootstrap.data. The stack grows down.
    // BL writes X30, leaving SP aligned to 16 bytes for the C callee.
    mov sp, x2
    bl kernel_entry
    // Even an accidental return cannot resume the retired loader.
1:
    wfe
    b 1b
