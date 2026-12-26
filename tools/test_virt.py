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
          b"MD-CORE AArch64 virt-10.0 DT PL011 base 9A00000 bytes 4096\r\n"
          b"Boot NVMe GPT EFI/BOOT/BOOTAA64.EFI\r\n"
          b"RAM base 48000000 pages 32768 conventional 23000 image 8 retained 9760\r\n"
          + SUCCESS)
MACHINE_MAP = ("FlatView #0\r\n"
               ' AS "memory", root: system\r\n'
               ' AS "cpu-memory-0", root: system\r\n'
               " Root memory region: system\r\n"
               "  0000000009a00000-0000000009a00fff (prio 0, i/o): pl011\r\n"
               "  0000000048000000-000000004fffffff (prio 0, ram): mach-virt.ram\r\n")


class ArmBoot(unittest.TestCase):
    def test_checkpoint_accepts_the_ram_and_uart_seen_by_the_cpu(self):
        self.assertEqual(virt.report(REPORT, mtree=MACHINE_MAP), REPORT)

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
                script.write_text(f"#!{sys.executable}\n" + fr'''
import json, re, socket, sys, time
from pathlib import Path

variables = Path('vars.fd')
assert variables.read_bytes() == Path(__file__).with_name('variables').read_bytes()
assert 'if=pflash,format={fmt},unit=1,file=vars.fd' in sys.argv
variables.write_bytes(b'changed')
Path('serial.log').write_bytes({REPORT!r})
fd = int(re.search(r'id=qmp,fd=(\d+)', ' '.join(sys.argv))[1])
with socket.socket(fileno=fd) as qmp, qmp.makefile('rb') as requests:
    qmp.sendall(b'{{"QMP":{{}}}}\n')
    assert json.loads(requests.readline())['execute'] == 'qmp_capabilities'
    qmp.sendall(b'{{"return":{{}}}}\n')
    assert json.loads(requests.readline()) == {{'execute': 'human-monitor-command',
                                                'arguments': {{'command-line': 'info mtree -f'}}}}
    qmp.sendall(b'{{"event":"RESUME"}}\n')
    qmp.sendall(json.dumps({{'return': {MACHINE_MAP!r}}}).encode() + b'\n')
    time.sleep(5)
''')
                script.chmod(0o700)
                for _ in range(2):
                    with redirect_stdout(StringIO()):
                        result = virt.boot(script, None, code, variables, b"disk", timeout=2)
                    self.assertEqual(result, (REPORT, MACHINE_MAP))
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

    def test_serial_and_stdout_cannot_replace_a_live_qemu_map(self):
        with TemporaryDirectory() as folder:
            script = Path(folder) / "fixture"
            script.write_text(f"#!/bin/sh\nprintf '{REPORT.decode()}' > serial.log\n"
                              f"printf '{MACHINE_MAP}'\nexec sleep 5\n")
            script.chmod(0o700)
            with self.assertRaisesRegex(TimeoutError, "QEMU memory map"):
                virt.observe([script], Path(folder), timeout=0.5)

    def test_invalid_handoff_must_refuse_unambiguously(self):
        self.assertEqual(virt.report(REFUSAL, negative=True), REFUSAL)
        for data in (REPORT, REFUSAL + SUCCESS, SUCCESS + REFUSAL, REPORT + REFUSAL, b""):
            with self.subTest(data=data), self.assertRaises(ValueError):
                virt.report(data, negative=True)

    def test_require_the_complete_native_report(self):
        banner = b"BdsDxe: starting Boot0001\r\n"
        self.assertEqual(virt.report(banner + REPORT, mtree=MACHINE_MAP), REPORT)
        for data in (REPORT.replace(b"EL1", b"EL0"), REPORT.replace(b"128", b"129"),
                     REPORT.replace(b"128", b"16400"), REPORT.replace(b"128", b"0"),
                     REPORT[REPORT.index(b"MD-CORE"):], REFUSAL + REPORT,
                     banner, banner + SUCCESS, REPORT[:-1], REPORT + REPORT,
                     b"prefix " + REPORT, REPORT.replace(b"AA64", b"X64"),
                     REPORT.replace(b"48000000", b"0"), REPORT.replace(b"9760", b"9761")):
            with self.subTest(data=data), self.assertRaises(ValueError):
                virt.report(data, mtree=MACHINE_MAP)

    def test_reject_mismatched_ram_and_uart_resources(self):
        for old, new, message in ((b"48000000", b"40000000", "RAM does not match"),
                                  (b"9A00000", b"9000000", "PL011 does not match"),
                                  (b"bytes 4096", b"bytes 8192", "PL011 does not match")):
            with self.subTest(field=old), self.assertRaisesRegex(ValueError, message):
                virt.report(REPORT.replace(old, new), mtree=MACHINE_MAP)
        with self.assertRaisesRegex(ValueError, "Invalid QEMU RAM"):
            virt.report(REPORT, mtree=MACHINE_MAP.replace("000000004fffffff", "0000000057ffffff"))

    def test_require_one_ram_range_and_one_uart_in_the_cpu_view(self):
        uart = MACHINE_MAP.splitlines(keepends=True)[-2]
        ram = MACHINE_MAP.splitlines(keepends=True)[-1]
        for machine_map, message in (
                (None, "Missing QEMU memory map"),
                (MACHINE_MAP.replace('AS "cpu-memory-0"', 'AS "dma"'), "CPU memory view"),
                (MACHINE_MAP.replace(uart, ""), "PL011 range"),
                (MACHINE_MAP + uart, "PL011 range"),
                (MACHINE_MAP + ram.replace("mach-virt.ram", "extra-ram"), "RAM range")):
            with self.subTest(message=message), self.assertRaisesRegex(ValueError, message):
                virt.report(REPORT, mtree=machine_map)


if __name__ == "__main__":
    unittest.main()
