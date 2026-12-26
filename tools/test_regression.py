"""tools/test_regression.py  |  Fail closed at the combined command boundary.

Keep the real runners and replace compilation and QEMU in a disposable
checkout. No firmware, display or guest is needed. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

import json
import os
from pathlib import Path
import shutil
from struct import pack_into
import subprocess
import sys
import textwrap
import time
from tempfile import TemporaryDirectory
import unittest

from ports import ROOT
from program import executable


class Regression(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.reports = self.root / ".build/regression"
        self.reports.mkdir(parents=True)
        for board in ("q35", "virt"):
            (self.reports / f"{board}.json").write_text('{"outcome":"passed"}')
        shutil.copytree(ROOT / "tools", self.root / "tools")
        (self.root / "Makefile").write_text("test-host:\n\t@echo host fixture\n")
        # Substitute a small PE for the compiler output. The runners
        # must still inspect it before launching any emulator.
        (self.root / "tools/build.py").write_text("")
        (self.root / "tools/build_programs.py").write_text("")
        self.image = bytearray(executable(bytes(8)))
        pack_into("<H", self.image, 0x98 + 68, 10)  # PE32+ EFI application
        self.arm = self.root / ".build/aarch64-virt"
        self.arm.mkdir()
        self.engine = self.root / "test engine"
        self.engine.write_text("#!/bin/sh\necho fixture\n")
        self.engine.chmod(0o700)

    def boot(self, *args):
        result = subprocess.run([sys.executable, "-B", "tools/regression.py", *args],
                                cwd=self.root, capture_output=True, text=True, timeout=12)
        self.assertNotEqual(result.returncode, 0)
        return result.stdout + result.stderr

    def outcome(self, board):
        return json.loads((self.reports / f"{board}.json").read_text())["outcome"]

    def boot_arm(self, script, *, timeout=None):
        for name in ("checkpoint.efi", "invalid.efi"):
            (self.arm / name).write_bytes(self.image)
        self.engine.write_text("#!/bin/sh\n"
                               'if [ "$1" = --version ]; then echo "QEMU emulator version fixture"; exit; fi\n'
                               + script)
        limit = ("--timeout", timeout) if timeout else ("--virt-timeout", "0.3")
        return self.boot("--arm-first", "--virt-qemu", str(self.engine),
                         "--virt-code", "Makefile", "--virt-vars", "Makefile", *limit)

    def test_wrong_machine_never_reaches_emulator(self):
        error = self.boot_arm("echo launched; exit 1")
        self.assertIn("aarch64", error)
        self.assertNotIn("launched", error)
        self.assertEqual(self.outcome("virt"), "failed")
        self.assertEqual(self.outcome("q35"), "pending")

    def substitute_runner(self, program):
        runner = self.root / "tools/virt.py"
        runner.rename(runner.with_name("arm_fixture.py"))
        runner.write_text("from arm_fixture import report\nif __name__ == '__main__':\n"
                          + textwrap.indent(program, "    "))

    def test_zero_exit_without_a_guest_report_cannot_pass(self):
        self.substitute_runner("print('MD-CORE ARM POST-UEFI OK')")
        error = self.boot_arm("exit 0")
        self.assertIn("virt failed", error)
        self.assertEqual(self.outcome("virt"), "failed")
        self.assertEqual(self.outcome("q35"), "pending")

    def test_missing_marker_and_unexpected_exit(self):
        pack_into("<H", self.image, 0x84, 0xaa64)  # COFF machine is now AArch64
        for script, expected in (("echo ArmVirt > serial.log; exec sleep 5", "Timed out"),
                                 ("exit 0", "QEMU exited")):
            with self.subTest(expected=expected):
                error = self.boot_arm(script)
                self.assertIn(expected, error)
                self.assertIn("virt failed", error)
                self.assertEqual(self.outcome("virt"), "failed")
                self.assertEqual(self.outcome("q35"), "pending")

    def test_missed_marker_retains_the_failing_guest_inputs(self):
        pack_into("<H", self.image, 0x84, 0xaa64)
        self.boot_arm("exit 0")
        details = json.loads((self.reports / "virt.json").read_text())
        self.assertEqual(details["outcome"], "failed")
        self.assertIn("QEMU exited", details["error"])
        self.assertEqual(details["machine"].split(",")[0], "virt-10.0")
        self.assertEqual(details["code"], str(self.root / "Makefile"))
        self.assertEqual(len(details["efi_sha256"]), 64)
        self.assertFalse(details.get("markers"))

    def test_signal_killing_runner_also_stops_the_guest(self):
        # The runner cannot execute its finally block after a fatal signal.
        # Leave a sleeping child in its group for the supervisor to reap.
        self.substitute_runner("""
import os
from pathlib import Path
import signal
import subprocess
child = subprocess.Popen(["sleep", "5"])
Path("guest").write_text(str(child.pid))
os.kill(os.getpid(), signal.SIGKILL)
""")
        error = self.boot_arm("exit 0")
        self.assertIn("virt failed", error)
        self.assert_guest_stopped(int((self.root / "guest").read_text()))

    def test_command_timeout_reaps_guest_and_removes_private_flash(self):
        pack_into("<H", self.image, 0x84, 0xaa64)
        child = self.root / "guest"
        error = self.boot_arm('echo "$$ $PWD" > "$(dirname "$0")/guest"\nexec sleep 10\n',
                              timeout="2")
        self.assertIn("virt failed", error)
        self.assertIn("timed out", error)
        pid, directory = child.read_text().strip().split(" ", 1)
        self.assertFalse(Path(directory).exists())
        self.assert_guest_stopped(int(pid))

    def assert_guest_stopped(self, pid):
        deadline = time.monotonic() + 1
        while time.monotonic() < deadline:
            try:
                os.kill(pid, 0)
            except ProcessLookupError:
                break
            time.sleep(0.02)
        else:
            self.fail("guest survived runner failure")

    def test_missing_q35_firmware_clears_both_previous_passes(self):
        pc = self.root / ".build/x86_64-q35"
        pc.mkdir()
        (pc / "monitor.efi").write_bytes(self.image)
        error = self.boot("--q35-code", "missing.fd", "--q35-vars", "missing-vars.fd",
                          "--q35-qemu", str(self.engine))
        self.assertIn("q35", error)
        self.assertIn("missing.fd", error)
        self.assertEqual(self.outcome("q35"), "failed")
        self.assertEqual(self.outcome("virt"), "pending")


if __name__ == "__main__":
    unittest.main()
