"""tools/ports.py  |  Select one CPU and board before building or booting.

CPU support for an object file does not imply firmware or board support.
Keep the supported boots explicit. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from dataclasses import dataclass
import os
from pathlib import Path
from struct import unpack_from

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / ".build"


@dataclass(frozen=True)
class CPU:
    arch: str
    machine: int
    sources: tuple
    stack: int

    def compiler(self):
        # Windows triples select COFF and the corresponding native ABI.
        return [os.getenv("CLANG", "clang"), f"--target={self.arch}-pc-windows-msvc"]

    def flags(self):
        return ["-std=c23", f"-DMD_STACK_BYTES={self.stack}", "-ffreestanding",
                "-mno-red-zone", "-mgeneral-regs-only", "-fno-stack-protector",
                "-fno-asynchronous-unwind-tables", "-fno-unwind-tables",
                "-fno-jump-tables", "-fno-optimize-sibling-calls", "-Wall", "-Wextra", "-Werror"]


CPUS = {
    "x86_64": CPU("x86_64", 0x8664, ("boot/efi.S", "hal/x86_64/takeover.S",
                                    "hal/entry.S", "hal/switch.S", "hal/handoff.S",
                                    "hal/x86_64/cpu.c", "hal/x86_64/window.c", "hal/x86_64/execution.c", "hal/x86_64/presentation.c",
                                    "hal/protection.c"), 16384),
    "aarch64": CPU("aarch64", 0xaa64, ("hal/aarch64/efi.S", "hal/aarch64/takeover.S"), 16384),
}
BOARDS = {
    "q35": ("boot/route.c", "hal/q35.c", "hal/q35/bar.c", "hal/q35/apic.c", "hal/q35/madt.c", "hal/q35/msix.c",
            "hal/q35/dmar.c", "hal/q35/vtd_layout.c",
            "hal/q35/discovery.c", "hal/q35/resources.c", "hal/q35/timer.c", "hal/q35/evidence.c", "hal/video.c", "hal/serial.c",
            "hal/keyboard.c", "hal/nvme_probe.c", "hal/vtd.c"),
    "virt": ("hal/virt/start.c", "hal/virt/binding.c", "hal/virt/tree.c"),
}
UEFI = ("boot/loader.c", "boot/map.c")
# Selected for both CPU and board independently of their native entry
# points. The inventory tracks remaining Stage 0 dependencies in these units.
CORE = ("microkernel/memory.c", "display/text.c", "hal/keys.c", "microkernel/start.c", "microkernel/process.c",
        "monitor/monitor.c", "monitor/stream.c", "monitor/transfer.c", "monitor/buffers.c",
        "monitor/hex.c", "monitor/disk.c", "driver/gpt.c", "monitor/program.c")


@dataclass(frozen=True)
class Port:
    cpu: CPU
    platform: str

    @property
    def output(self):
        return BUILD / f"{self.cpu.arch}-{self.platform}"

    def sources(self):
        # The first Arm milestone ends before device or user execution.
        shared = CORE if self.platform == "q35" else ("microkernel/memory.c",)
        return sorted(Path(p) for p in shared + UEFI + self.cpu.sources + BOARDS[self.platform])

    def includes(self):
        return ["-I", f"hal/{self.cpu.arch}", "-I", f"hal/{self.platform}"]


def selected(*, q35_only=False):
    arch = os.getenv("ARCH", "x86_64")
    board = os.getenv("PLATFORM", "q35")
    if (arch, board) == ("aarch64", "virt"):
        if q35_only:
            raise SystemExit("aarch64/virt: monitor and user programs are Q35 only")
        return Port(CPUS[arch], board)
    if (arch, board) != ("x86_64", "q35"):
        raise SystemExit(f"Unsupported CPU/board pair {arch}/{board}")
    return Port(CPUS[arch], board)


def check_object(source, cpu, obj):
    # A regular COFF file starts with a 20-byte header. Read the machine
    # word from the output independently of the command that produced it.
    with obj.open("rb") as stream:
        header = stream.read(20)
    actual = int.from_bytes(header[:2], "little")
    if len(header) != 20 or actual != cpu.machine:
        raise ValueError(f"{source} for {cpu.arch}: COFF machine {actual:#06x}, expected {cpu.machine:#06x}")


def check_pe(data, cpu, unit):
    # Verify the machine in the linked bytes before any image is embedded,
    # published or offered to firmware. The DOS header locates the PE header.
    if data[:2] == b"MZ" and len(data) >= 64:
        pe, = unpack_from("<I", data, 60)
        if (pe + 24 <= len(data) and data[pe:pe+4] == b"PE\0\0"
                and unpack_from("<H", data, pe + 4)[0] == cpu.machine):
            return
    raise ValueError(f"{unit}: expected {cpu.arch} PE image")


def check_efi(data, cpu, unit):
    check_pe(data, cpu, unit)
    pe, = unpack_from("<I", data, 60)
    sections, = unpack_from("<H", data, pe + 6)
    size, = unpack_from("<H", data, pe + 20)
    opt = pe + 24
    table = opt + size
    if (size < 112 or table + 40 * sections > len(data)
            or unpack_from("<H", data, opt)[0] != 0x20b
            or unpack_from("<H", data, opt + 68)[0] != 10):
        raise ValueError(f"{unit}: expected {cpu.arch} PE32+ EFI application")
    # The entry must name initialized executable bytes of the selected
    # file, never alignment padding or a writable data page.
    entry, = unpack_from("<I", data, opt + 16)
    width = 4 if cpu.arch == "aarch64" else 1
    for sh in range(table, table + 40 * sections, 40):
        length, rva, raw, offset = unpack_from("<IIII", data, sh + 8)
        flags, = unpack_from("<I", data, sh + 36)
        if (rva and rva <= entry and entry + width <= rva + min(length, raw)
                and table + 40 * sections <= offset and offset + raw <= len(data)
                and flags & 0xa0000000 == 0x20000000
                and entry % width == 0):
            return
    raise ValueError(f"{unit}: invalid {cpu.arch} EFI entry")


def publish(port, image):
    verify = check_efi if image.suffix == ".efi" else check_pe
    verify(image.read_bytes(), port.cpu, image.name)
    path = port.output / image.name
    image.replace(path)
    # Keep traditional terminal paths for the original Q35 port only.
    # Replace the link atomically. A runner reads the selected path directly.
    if (port.cpu.arch, port.platform) == ("x86_64", "q35"):
        alias = image.parent / (image.name + ".link")
        alias.symlink_to(path.relative_to(BUILD))
        alias.replace(BUILD / image.name)
    print(f"Built {path.relative_to(ROOT)}")
