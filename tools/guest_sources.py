"""tools/guest_sources.py | Classify guest translation units for the two CPU builds.

Paths are repository-relative. Portable C may use common declarations but
must work without native instructions or knowledge of target state. Include
dependencies count too. See docs/README.md for the build checks.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

PORTABLE = (
    "display/text.c",
    "hal/keys.c",
    "monitor/buffers.c",
    "monitor/hex.c",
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
        "Firmware calls tail-jump with x64 arguments and entry replaces RSP.",
        "Keep calling convention and stack transition native to each target.",
    ),
    "boot/loader.c": (
        "UEFI adapter",
        "Uses x64 service slots and executes cli/hlt if firmware exit fails.",
        "Separate native failure handling and verify handoff and exit on both firmware builds.",
    ),
    "driver/nvme.c": (
        "NVMe driver and unprivileged CPU support",
        "Queue ordering, polling and exit use x86 mfence, pause and int 0x80.",
        "Move these operations to native support. Build the protocol for both CPUs "
        "and repeat DMA denial, revocation and disk reads on Q35.",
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
        "Combines x86 paging and descriptor setup with Q35 BAR windows and the APIC slice timer.",
        "Split board ranges and routes from native CPU protection. Both remain port code.",
    ),
    "hal/q35.c": (
        "Q35 board",
        "Uses PCI configuration ports and checks the Q35 host bridge.",
        "Discovery and device takeover remain board operations.",
    ),
    "hal/serial.c": (
        "Q35 board and x64 CPU",
        "Combines COM1 and Q35 reset ports with cli, sti and hlt.",
        "Separate native CPU halt and wait operations from board UART and reset code.",
    ),
    "hal/switch.S": (
        "x64 CPU",
        "Exchanges the kernel stack and x64 ring 3 register frame.",
        "Saving and restoring the native frame stays with the CPU.",
    ),
    "hal/video.c": (
        "Q35 board",
        "Validates a fixed VGA aperture against Q35 PCI windows and the NVMe BAR.",
        "Keep aperture checks on the board when sharing surface geometry checks.",
    ),
    "hal/vtd.c": (
        "Q35 board",
        "Programs Intel VT-d tables and uses x86 clflush to publish updates.",
        "Keep remapping board-specific and delegate cache maintenance to native CPU code.",
    ),
    "microkernel/process.c": (
        "Microkernel Process and x64 CPU",
        "Reads and writes the x64 frame, checks selectors and flags, reads CR2 "
        "and embeds x86 test code.",
        "Move frame handling and probes to the CPU. Exercise calls, exits, faults, "
        "preemption and unsafe resume with a synthetic CPU.",
    ),
    "microkernel/start.c": (
        "Microkernel accounting and Q35 board",
        "Bounds the image by a zero-based Q35 RAM bank ending at 128 MiB "
        "and requires a Q35 DMA proof before the prompt.",
        "Supply board ranges and separate board startup. Test shared accounting "
        "with nonzero RAM bases, holes and reserved pages.",
    ),
    "monitor/disk.c": (
        "Monitor boot identity, Q35/OVMF route and GPT protocol",
        "Matches one OVMF PCI route and reads GPT words in native little-endian order.",
        "Pass in board route evidence and decode little-endian fields explicitly. "
        "Reject a mismatched disk on the Q35 fixture.",
    ),
    "monitor/monitor.c": (
        "Monitor, x64 CPU and Q35 board",
        "Prints x64 registers and Q35 memory totals and interprets RAX as exit status.",
        "Use target-rendered snapshots, supplied memory totals and explicit Process status. "
        "Test REGS and completion without x86 registers.",
    ),
    "monitor/program.c": (
        "Monitor image validator and x64 CPU ABI",
        "The PE32+ machine filter accepts only x64 (0x8664).",
        "Supply target machine, ABI, layout and entry constraints and reject "
        "wrong-target images before staging.",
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
