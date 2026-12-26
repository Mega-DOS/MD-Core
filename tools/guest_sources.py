"""tools/guest_sources.py | Classify guest translation units for the two CPU builds.

Paths are repository-relative. Portable C may use common declarations but
must work without native instructions or knowledge of target state. Include
dependencies count too. See docs/README.md for the build checks.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

PORTABLE = (
    "boot/map.c", "boot/route.c",
    "microkernel/memory.c",
    "display/text.c",
    "driver/nvme.c", "driver/gpt.c",
    "microkernel/process.c",
    "hal/keys.c",
    "monitor/buffers.c",
    "monitor/hex.c",
    "monitor/monitor.c",
    "monitor/program.c",
    "monitor/stream.c",
    "monitor/transfer.c",
)

# Each exception names the owner, the dependency and the change that removes
# it. Native implementations stay with their port even after common code moves.
_STREAM_CALL = (
    "Unprivileged CPU support",
    "programs/streams.h binds r8 and uses x86 int 0x81 for stream calls.",
    "Move raw call entry into native support and compile the caller for both CPUs.",
)

EXCEPTIONS = {
    "boot/efi.S": (
        "UEFI adapter and x64 CPU",
        "Firmware calls tail-jump with x64 arguments.",
        "Keep firmware table jumps native to each target.",
    ),
    "boot/loader.c": (
        "UEFI adapter",
        "Uses 64-bit UEFI layouts and the selected board table and CPU halt path.",
        "Keep the selected firmware entry contracts on both CPUs.",
    ),
    "hal/aarch64/efi.S": (
        "AArch64 UEFI adapter", "Uses X16 for table dispatch and preserves X30.",
        "Keep the native dispatch stubs with their firmware calling convention.",
    ),
    "hal/aarch64/takeover.S": (
        "AArch64 CPU", "Masks exceptions, installs SP from X2 and enters native C.",
        "Keep the stack switch with its Arm assembly proof.",
    ),
    "hal/virt/binding.c": (
        "Arm virt board", "Requires a UEFI-backed tree and an unclaimed PL011 page.",
        "Keep selection and ownership of the inherited console with this board.",
    ),
    "hal/virt/tree.c": (
        "Arm virt board", "Decodes virt device tree bindings, PL011, flash and clock resources.",
        "Keep compatible device selection with the board using those resources.",
    ),
    "hal/virt/start.c": (
        "Arm virt board", "Checks the NVMe fixture and discovered memory, then polls PL011.",
        "Keep board-specific discovery and serial evidence with the board.",
    ),
    "driver/x86_64/support.c": (
        "x64 user ABI", "Uses MFENCE, PAUSE and the INT 80h exit gate.",
        "Keep the instructions in the separately linked user library.",
    ),
    "driver/aarch64/support.c": (
        "AArch64 user ABI probe", "Uses DMB SY, YIELD and a provisional SVC 0 binding.",
        "Keep support native. Verify the exit binding before any Arm user launch.",
    ),
    "hal/x86_64/execution.c": (
        "x64 CPU",
        "Owns the native frame, selector checks, diagnostics, driver entry and probe instructions.",
        "The native adapter and embedded driver image must match the selected CPU.",
    ),
    "hal/x86_64/takeover.S": (
        "x64 CPU",
        "Enters the kernel with an x64 stack top in R8 and four argument slots.",
        "Keep the x64 stack switch and its proof together.",
    ),
    "hal/q35/timer.c": (
        "Q35 board",
        "Arms and cancels the local APIC one-shot timer.",
        "Timer register programming stays on the board.",
    ),
    "hal/entry.S": (
        "x64 CPU",
        "Installs x86 descriptors and saves the interrupt frame.",
        "Descriptor loads and interrupt entry remain native CPU operations.",
    ),
    "hal/handoff.S": (
        "x64 CPU",
        "GO disables interrupts, replaces RSP and jumps via RCX.",
        "The final stack switch and branch belong to the native CPU.",
    ),
    "hal/keyboard.c": (
        "Q35 board",
        "Drives the i8042 through x86 I/O ports 0x60 and 0x64.",
        "Keep port access on this board. The scan decoder is already separate.",
    ),
    "hal/nvme_probe.c": (
        "Q35 board",
        "Tests VT-d with NVMe admin queues under inherited mappings and x86 fences.",
        "Keep this DMA proof specific to the Q35 requester and remapper.",
    ),
    "hal/protection.c": (
        "x64 CPU and Q35 board",
        "Installs x86 descriptors and translations for selected board windows.",
        "Keep page table and descriptor formats with the CPU.",
    ),
    "hal/x86_64/cpu.c": (
        "x64 CPU", "Validates CPUID, MSRs and four-level paging before flushing tables.",
        "Native register encodings and cache maintenance stay with the CPU.",
    ),
    "hal/x86_64/window.c": (
        "x64 CPU", "Walks four-level x86 page tables and sets MMIO access bits.",
        "Keep descriptors and transient page ownership in the CPU adapter.",
    ),
    "hal/q35/dmar.c": (
        "Q35 board", "Matches the single root bus and QEMU's synthetic I/O APIC scope.",
        "Keep the supported PCI hierarchy and reservation policy with the board.",
    ),
    "hal/q35/vtd_layout.c": (
        "Q35 board", "Restricts legacy VT-d registers to the noncoherent QEMU profile.",
        "Keep remapping capabilities with the board that owns the DMA contract.",
    ),
    "hal/q35/msix.c": (
        "Q35 board", "The QEMU capability policy excludes MSI-X from two register pages.",
        "Keep the allowlist and grant geometry with the Q35 board.",
    ),
    "hal/q35/apic.c": (
        "Q35 board", "Owns the live xAPIC, I/O APIC and PIC registers.",
        "Keep the physical interrupt routes with the board that masks them.",
    ),
    "hal/q35/madt.c": (
        "Q35 board", "Checks the MADT for the single CPU and legacy IRQ wiring.",
        "Keep topology restrictions with the Q35 interrupt controller.",
    ),
    "hal/q35/bar.c": (
        "Q35 board", "Checks PCI BAR sizing and conflicts with Q35 address ranges.",
        "Keep board apertures on Q35 when sharing PCI field decoding.",
    ),
    "hal/q35/resources.c": (
        "Q35 board", "Matches FADT reset and optional SPCR fields to the designated ISA devices.",
        "Keep console authorization and reset allowlists with the board.",
    ),
    "hal/q35/discovery.c": (
        "Q35 board",
        "Reconciles Q35 PCIEXBAR and the PC memory layout with ACPI and UEFI.",
        "Keep decoder and firmware agreement checks with the board.",
    ),
    "hal/q35.c": (
        "Q35 board",
        "Uses PCI configuration ports and checks the Q35 host bridge.",
        "Discovery and device takeover remain board operations.",
    ),
    "hal/serial.c": (
        "Q35 board and x64 CPU",
        "Checks 16550A register semantics and binds console routes and reset on Q35.",
        "UART and reset ports stay on the board.",
    ),
    "hal/switch.S": (
        "x64 CPU",
        "Exchanges x64 frames and writes the Q35 xAPIC EOI pointer on stale ticks.",
        "The CPU owns native frames. Q35 supplies the mapped 32-bit EOI register.",
    ),
    "hal/video.c": (
        "Q35 board",
        "Checks the measured VGA BAR against Q35 ECAM, chipset limits and NVMe.",
        "Keep aperture checks on the board when sharing surface geometry checks.",
    ),
    "hal/vtd.c": (
        "Q35 board",
        "Programs Intel VT-d tables and requests CPU cache maintenance.",
        "Remapping stays with the board.",
    ),
    "microkernel/start.c": (
        "Q35 bootstrap",
        "Requires the armed monitor, board console, x64 protection and Q35 DMA proof.",
        "Keep the Q35 startup sequence separate from shared physical accounting.",
    ),
    "monitor/disk.c": (
        "Monitor boot identity and Q35/OVMF route",
        "Matches the observed PCI requester to the Q35 boot route.",
        "Keep the board-specific path binding out of the common GPT validator.",
    ),
    "hal/x86_64/presentation.c": (
        "x64 CPU",
        "Defines the native PE entry ABI and renders x64 register copies and faults.",
        "Keep the image profile and diagnostics with the selected CPU.",
    ),
    "hal/q35/evidence.c": (
        "Q35 board",
        "Displays Q35 RAM, controller and VT-d evidence recorded at startup.",
        "Board-specific evidence stays with the board.",
    ),
    "programs/copy.c": _STREAM_CALL,
    "programs/count.c": _STREAM_CALL,
    "programs/start.S": (
        "Unprivileged x64 CPU support",
        "Receives RCX/RDX, reserves x64 argument slots and exits via int 0x80.",
        "Program entry and exit stubs remain native to each CPU ABI.",
    ),
    "programs/tests/pause.c": _STREAM_CALL,
    "programs/tests/probe.c": _STREAM_CALL,
    "programs/tests/producer.c": _STREAM_CALL,
}
