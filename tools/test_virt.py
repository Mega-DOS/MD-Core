"""tools/test_virt.py  |  Check Arm boot evidence without a guest.

Use PL011 transcripts and disposable host files. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from contextlib import redirect_stdout
from io import StringIO
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest

import virt

SUCCESS = b"MD-CORE ARM POST-UEFI OK\r\n"
REFUSAL = b"MD-CORE ARM HANDOFF REFUSED\r\n"
REPORT = (b"UEFI revision 131142 firmware 42\r\n"
          b"Native EL1  stack used 128\r\n"
          b"MD-CORE AArch64 virt-10.0 DT PL011\r\n"
          b"Boot NVMe GPT EFI/BOOT/BOOTAA64.EFI\r\n"
          b"RAM base 40000000 pages 32768 conventional 23000 image 8 retained 9760\r\n"
          + SUCCESS)


class ArmBoot(unittest.TestCase):
    def test_refuse_q35_before_opening_any_image(self):
        result = subprocess.run([sys.executable, "-B", virt.__file__],
                                env=dict(os.environ, ARCH="x86_64", PLATFORM="q35"),
                                capture_output=True, text=True, timeout=5)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("ARCH=aarch64 PLATFORM=virt", result.stderr)

    def test_each_boot_uses_a_private_variable_store(self):
        with TemporaryDirectory() as folder:
            root = Path(folder)
            script = root / "fixture"
            code, variables = root / "code", root / "variables"
            code.write_bytes(b"firmware")
            qcow = b"QFI\xfb" + (3).to_bytes(4, "big") + bytes(96)
            for template, fmt in ((b"raw template", "raw"), (qcow, "qcow2")):
                variables.write_bytes(template)
                # Stand in for QEMU at the process boundary. Require a
                # pristine store, then simulate a firmware variable write.
                script.write_text(
                    "#!/bin/sh\nset -e\n"
                    'cmp vars.fd "$(dirname "$0")/variables"\n'
                    f'echo "$*" | grep -q "format={fmt},unit=1,file=vars.fd"\n'
                    "echo changed > vars.fd\n"
                    f"printf '{REPORT.decode()}' > serial.log\nexec sleep 5\n")
                script.chmod(0o700)
                for _ in range(2):
                    with redirect_stdout(StringIO()):
                        result = virt.boot(script, None, code, variables, b"disk", timeout=2)
                    self.assertEqual(result, REPORT)
                    self.assertEqual(variables.read_bytes(), template)

    def test_variable_copy_must_not_reference_other_files(self):
        with TemporaryDirectory() as folder:
            template = Path(folder) / "vars"
            for field in (15, 79):  # backing file offset or external data file flag
                header = bytearray(b"QFI\xfb" + (3).to_bytes(4, "big") + bytes(96))
                header[field] = 4
                template.write_bytes(header)
                with self.subTest(field=field), self.assertRaisesRegex(ValueError, "self-contained"):
                    virt.boot("false", None, template, template, b"disk", timeout=2)

    def test_checkpoint_must_stay_halted_until_the_host_stops_qemu(self):
        with TemporaryDirectory() as folder:
            # A reset just after the marker exits QEMU with -no-reboot.
            script = Path(folder) / "fixture"
            script.write_text(f"#!/bin/sh\nprintf '{REPORT.decode()}' > serial.log\nsleep 0.08\n")
            script.chmod(0o700)
            with self.assertRaisesRegex(RuntimeError, "QEMU exited"):
                virt.observe([script], Path(folder), timeout=1)

    def test_firmware_only_times_out(self):
        with TemporaryDirectory() as folder:
            script = Path(folder) / "fixture"
            script.write_text("#!/bin/sh\necho ArmVirt > serial.log\nexec sleep 5\n")
            script.chmod(0o700)
            with self.assertRaisesRegex(TimeoutError, "PL011"):
                virt.observe([script], Path(folder), timeout=0.1)

    def test_invalid_handoff_must_refuse_unambiguously(self):
        self.assertEqual(virt.report(REFUSAL, negative=True), REFUSAL)
        for data in (REPORT, REFUSAL + SUCCESS, SUCCESS + REFUSAL, REPORT + REFUSAL, b""):
            with self.subTest(data=data), self.assertRaises(ValueError):
                virt.report(data, negative=True)

    def test_require_the_complete_native_report(self):
        banner = b"BdsDxe: starting Boot0001\r\n"
        self.assertEqual(virt.report(banner + REPORT), REPORT)
        for data in (REPORT.replace(b"EL1", b"EL0"), REPORT.replace(b"128", b"129"),
                     REPORT.replace(b"128", b"16400"), REPORT.replace(b"128", b"0"),
                     REPORT[REPORT.index(b"MD-CORE"):], REFUSAL + REPORT,
                     banner, banner + SUCCESS, REPORT[:-1], REPORT + REPORT,
                     b"prefix " + REPORT, REPORT.replace(b"AA64", b"X64"),
                     REPORT.replace(b"40000000", b"0"), REPORT.replace(b"9760", b"9761")):
            with self.subTest(data=data), self.assertRaises(ValueError):
                virt.report(data)


if __name__ == "__main__":
    unittest.main()
