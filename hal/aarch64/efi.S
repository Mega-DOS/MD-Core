// hal/aarch64/efi.S  |  Dispatch the loader's calls to 64-bit Arm UEFI.
//
// The loader calls each label with BL. X0 through X7 and then the stack
// carry arguments. X30 holds the return address. X16 is scratch. BR leaves
// X30 and SP alone so firmware returns straight to C with status in X0.
// See ../../boot/docs/README.md for the lifetime of the service tables.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

.text
.globl firmware_locate
firmware_locate:
    // ADRP finds the page of the relocated global. The first LDR uses
    // its offset within that page to read the table address. The second
    // reads LocateDevicePath at byte 184 of EFI_BOOT_SERVICES.
    adrp x16, boot_services
    ldr x16, [x16, :lo12:boot_services]
    ldr x16, [x16, #184]
    br x16

.globl firmware_read
firmware_read:
    // X0 is already the Block I/O interface. ReadBlocks follows three
    // eight-byte fields (revision, media pointer and Reset).
    ldr x16, [x0, #24]
    br x16

.globl firmware_blt
firmware_blt:
    // X0 names Graphics Output. Blt follows two function pointers.
    // X1 holds the pixel buffer, X2 the operation, X3..X6 the source
    // and destination coordinates, X7 the width. Leave height and stride
    // on the stack so firmware receives the whole call and returns to C.
    ldr x16, [x0, #16]
    br x16

.globl firmware_protocol
firmware_protocol:
    adrp x16, boot_services
    ldr x16, [x16, :lo12:boot_services]
    ldr x16, [x16, #152]    // HandleProtocol
    br x16

.globl firmware_locate_protocol
firmware_locate_protocol:
    adrp x16, boot_services
    ldr x16, [x16, :lo12:boot_services]
    ldr x16, [x16, #320]    // LocateProtocol
    br x16

.globl firmware_variable
firmware_variable:
    // GetVariable is a runtime service. Only ask for BootCurrent before exit.
    adrp x16, runtime_services
    ldr x16, [x16, :lo12:runtime_services]
    ldr x16, [x16, #72]
    br x16

.globl firmware_map
firmware_map:
    adrp x16, boot_services
    ldr x16, [x16, :lo12:boot_services]
    ldr x16, [x16, #56]     // GetMemoryMap returns the key through X2.
    br x16

.globl firmware_exit
firmware_exit:
    adrp x16, boot_services
    ldr x16, [x16, :lo12:boot_services]
    ldr x16, [x16, #232]    // ExitBootServices takes the key in X1.
    br x16
