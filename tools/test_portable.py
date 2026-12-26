"""tools/test_portable.py  |  Exercise the guest compiler on a host alone.

Use real temporary C files and object headers. Never replace a bootable
image to test a failure. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

import portable


class PortableBuild(unittest.TestCase):
    def test_common_source_produces_two_real_objects(self):
        with TemporaryDirectory() as tmp:
            for cpu, expected in (("x86_64", b"\x64\x86"), ("aarch64", b"\x64\xaa")):
                obj = Path(tmp) / (cpu + ".obj")
                portable.compile_unit(Path("display/text.c"), cpu, obj)
                self.assertEqual(obj.read_bytes()[:2], expected)

    def test_reject_an_x64_object_in_the_arm_set(self):
        with TemporaryDirectory() as tmp:
            source = Path("monitor/stream.c")
            obj = Path(tmp) / "stream.obj"
            portable.compile_unit(source, "x86_64", obj)
            with self.assertRaisesRegex(ValueError, "monitor/stream.c.*aarch64.*8664"):
                portable.check_object(source, portable.CPUS["aarch64"], obj)

    def test_machine_dependency_names_source_and_target(self):
        with TemporaryDirectory() as tmp:
            source = Path(tmp) / "common.c"
            source.write_text('void pause_here(void) { __asm__ volatile("mfence"); }')
            portable.compile_unit(source, "x86_64", Path(tmp) / "good.obj")
            with self.assertRaisesRegex(ValueError, "common.c.*aarch64"):
                portable.compile_unit(source, "aarch64", Path(tmp) / "bad.obj")

    def test_driver_support_must_match_the_protocol_cpu(self):
        from driver_objects import check_driver, support
        with TemporaryDirectory() as tmp:
            protocol, native = Path(tmp) / "nvme.obj", Path(tmp) / "support.obj"
            for cpu in ("aarch64", "x86_64"):
                portable.compile_unit(Path("driver/nvme.c"), cpu, protocol)
                portable.compile_unit(support(cpu), cpu, native)
                check_driver(portable.CPUS[cpu], protocol, native)
            # Preserve the machine field but remove the MFENCE instruction.
            damaged = native.read_bytes().replace(bytes.fromhex("0faef0"), bytes(3))
            native.write_bytes(damaged)
            with self.assertRaisesRegex(ValueError, "driver_order"):
                check_driver(portable.CPUS["x86_64"], protocol, native)
            portable.compile_unit(support("aarch64"), "aarch64", native)
            with self.assertRaisesRegex(ValueError, "support.*x86_64.*aa64"):
                check_driver(portable.CPUS["x86_64"], protocol, native)

    def test_inventory_reports_new_and_retired_units(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            for name in ("port/new.S", "programs/tests/tool.c", "monitor/tests/host.c",
                         "tools/host.c", ".build/tools/ignored.c"):
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.touch()
            retired = {"old.c": ("HAL", "old timer", "replace timer")}
            with self.assertRaisesRegex(ValueError, "port/new.S.*programs/tests/tool.c.*old.c"):
                portable.check_inventory(root, (), retired)
            portable.check_inventory(root, ("programs/tests/tool.c",),
                                     {"port/new.S": ("CPU", "entry", "per CPU")})


if __name__ == "__main__":
    unittest.main()
