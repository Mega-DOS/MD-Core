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
    def test_crossed_pair_and_reserved_port_cannot_reuse_an_image(self):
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
                    ("aarch64", "virt", "run", "Arm boot"),
                    ("aarch64", "virt", "runner", "Arm boot")):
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

    def test_selected_stubs_include_the_actual_boot_entry(self):
        from build import prepare_assembly
        port = Port(CPUS["x86_64"], "q35")
        with TemporaryDirectory() as tmp:
            sources = [p for p in port.sources() if p.name != "efi.S"]
            with self.assertRaisesRegex(ValueError, "Assembly contract"):
                prepare_assembly(port, Path(tmp), sources)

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
