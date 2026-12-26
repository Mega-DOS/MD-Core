"""tools/test_ports.py  |  Exercise build selection without booting a guest.

Negative requests must fail before the runner reads any image. Use a
private checkout for those requests. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

import os
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory
import unittest

from build import ROOT
from ports import CPUS, Port


class PortSelection(unittest.TestCase):
    def test_crossed_pair_and_unsupported_programs_cannot_reuse_an_image(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            shutil.copyfile(ROOT / "Makefile", root / "Makefile")
            shutil.copytree(ROOT / "tools", root / "tools")
            previous = root / ".build/monitor.efi"
            previous.parent.mkdir()
            previous.write_bytes(b"previous x64 image")
            for arch, platform, action, message in (
                    ("x86_64", "virt", "build", "Unsupported"),
                    ("aarch64", "q35", "programs", "Unsupported"),
                    ("aarch64", "virt", "programs", "Q35 only"),
                    ("aarch64", "virt", "runner", "Q35 only")):
                with self.subTest(arch=arch, platform=platform, action=action):
                    command = ["python3", "-B", "tools/q35.py"] if action == "runner" else [
                        "make", action, f"ARCH={arch}", f"PLATFORM={platform}"]
                    result = subprocess.run(command, env=dict(os.environ, ARCH=arch, PLATFORM=platform),
                                            cwd=root, text=True, capture_output=True, timeout=10)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn(message, result.stderr)
                    self.assertIn(f"{arch}/{platform}", result.stderr)
                    self.assertEqual(previous.read_bytes(), b"previous x64 image")
                    self.assertEqual(list(previous.parent.iterdir()), [previous])

    def test_arm_has_its_own_efi_and_only_the_shared_startup(self):
        arm = Port(CPUS["aarch64"], "virt")
        sources = arm.sources()
        for name in ("hal/aarch64/efi.S", "hal/aarch64/takeover.S", "hal/virt/start.c",
                     "hal/virt/binding.c", "hal/virt/tree.c",
                     "boot/loader.c", "boot/map.c", "microkernel/memory.c"):
            self.assertIn(Path(name), sources)
        self.assertFalse(any("x86_64" in str(p) or "q35" in str(p)
                             or p.parts[0] in ("driver", "monitor") for p in sources))

    def test_efi_requires_an_initialized_aligned_entry_and_firmware_subsystem(self):
        from program import executable
        from ports import check_efi
        from struct import pack_into
        # Reuse the one-section PE builder. No instruction is executed.
        image = bytearray(executable(bytes(8)))
        pack_into("<H", image, 0x84, 0xaa64)
        opt = 0x98
        with self.assertRaisesRegex(ValueError, "EFI application"):
            check_efi(image, CPUS["aarch64"], "fixture")
        pack_into("<H", image, opt + 68, 10)
        check_efi(image, CPUS["aarch64"], "fixture")
        with self.assertRaisesRegex(ValueError, "x86_64"):
            check_efi(image, CPUS["x86_64"], "fixture")
        for entry in (0, 0x1001, 0x1008):
            pack_into("<I", image, opt + 16, entry)
            with self.assertRaisesRegex(ValueError, "EFI entry"):
                check_efi(image, CPUS["aarch64"], "fixture")

        # The entry is aligned, but a five-byte .text leaves only one
        # byte at +4. A64 requires a whole four-byte instruction.
        pack_into("<I", image, opt + 16, 0x1004)
        pack_into("<I", image, opt + 240 + 8, 5)
        with self.assertRaisesRegex(ValueError, "EFI entry"):
            check_efi(image, CPUS["aarch64"], "fixture")

    def test_all_common_kernel_sources_reach_the_selected_image(self):
        from guest_sources import PORTABLE
        sources = Port(CPUS["x86_64"], "q35").sources()
        # Compiling on two CPUs never gives an upload or driver permission
        # to join the privileged link. Require explicit membership there.
        for unit in PORTABLE:
            if Path(unit).parts[0] in ("boot", "display", "hal", "microkernel", "monitor"):
                self.assertIn(Path(unit), sources)
        # The monitor needs only the pure parser after retirement. No
        # driver entry point, queue operations or uploads may be linked.
        self.assertEqual([p for p in sources if p.parts[0] in ("driver", "programs")],
                         [Path("driver/gpt.c")])

    def test_selected_stubs_include_the_actual_boot_entry(self):
        from build import prepare_assembly
        port = Port(CPUS["x86_64"], "q35")
        with TemporaryDirectory() as tmp:
            sources = [p for p in port.sources() if p.name != "efi.S"]
            with self.assertRaisesRegex(ValueError, "Assembly contract"):
                prepare_assembly(port, Path(tmp), sources)

    def test_firmware_tail_jump_cannot_move_the_callers_stack(self):
        from build import prepare_assembly
        port = Port(CPUS["x86_64"], "q35")
        with TemporaryDirectory() as tmp:
            work = Path(tmp)
            adapter = work / "boot/efi.S"
            adapter.parent.mkdir()
            source = (ROOT / "boot/efi.S").read_text()
            selected = [p if p.name != "efi.S" else adapter for p in port.sources()]
            for edit in ("pop %rax", "add $32, %rsp"):
                adapter.write_text(source.replace("firmware_exit:", "firmware_exit:\n    " + edit))
                with self.assertRaisesRegex(ValueError, "UEFI adapter"):
                    prepare_assembly(port, work, selected)

    def test_wrong_boot_stack_register_is_not_a_verified_stub(self):
        from build import check_takeover
        source = (ROOT / "hal/x86_64/takeover.S").read_text()
        check_takeover(source)
        with self.assertRaisesRegex(ValueError, "stack entry"):
            check_takeover(source.replace("%r8", "%rdx"))

    def test_reject_wrong_machine_before_running(self):
        from program import EXIT, executable
        from ports import check_pe
        data = executable(EXIT)
        check_pe(data, CPUS["x86_64"], "fixture")
        with self.assertRaisesRegex(ValueError, "fixture.*aarch64"):
            check_pe(data, CPUS["aarch64"], "fixture")


if __name__ == "__main__":
    unittest.main()
