"""tools/test_engine.py  |  Exercise host discovery without booting guests.

Use disposable PATH and firmware trees. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from contextlib import redirect_stdout
from io import StringIO
import os
from pathlib import Path
import plistlib
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

import engine


class Discovery(unittest.TestCase):
    def setUp(self):
        folder = TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name).resolve()
        self.local = self.root / "firmware"
        self.local.mkdir()
        self.utm = self.root / "UTM"
        self.resources = self.utm / "Resources/qemu"
        self.resources.mkdir(parents=True)
        for context in (patch.object(engine, "BUILD", self.root),
                        patch.object(engine, "UTM", self.utm),
                        patch.dict(os.environ, PATH=str(self.root), clear=True)):
            context.start()
            self.addCleanup(context.stop)

    def executable(self, name):
        path = self.root / name
        path.touch(mode=0o700)
        return path

    def test_standalone_uses_its_own_resources_and_local_firmware(self):
        for arch, store in (("x86_64", "i386"), ("aarch64", "aarch64")):
            qemu = self.executable("qemu-system-" + arch)
            code = self.local / f"edk2-{arch}-code.fd"
            variables = self.local / f"edk2-{store}-vars.fd"
            code.touch()
            variables.touch()
            self.assertEqual(engine.resolve(arch, self.root), (qemu, None, code, variables))

    def test_explicit_choices_override_environment_and_never_fall_back(self):
        os.environ["QEMU"] = "other"
        os.environ["QEMU_AARCH64"] = "arm"
        other = self.executable("other")
        arm = self.executable("arm")
        chosen = self.executable("chosen")
        options = dict(code=other, variables=arm, resources=self.local)
        self.assertEqual(engine.resolve("x86_64", self.root, **options)[0], other)
        self.assertEqual(engine.resolve("aarch64", self.root, **options)[0], arm)
        self.assertEqual(engine.resolve("aarch64", self.root, chosen, **options),
                         (chosen, self.local, other, arm))
        for key, invalid in (("qemu", "missing"), ("resources", chosen),
                             ("code", self.local), ("variables", self.root / "missing")):
            with self.subTest(key=key), self.assertRaises(ValueError):
                engine.resolve("x86_64", self.root, **dict(options, **{key: invalid}))

    def test_utm_adapter_and_firmware_match_the_selected_cpu(self):
        (self.utm / "Info.plist").write_bytes(plistlib.dumps({"CFBundleShortVersionString": "1"}))
        # The compiler fixture records the framework linked into the adapter.
        self.executable("clang").write_text('#!/bin/sh\necho "$5" > "$8"\n/bin/chmod +x "$8"\n')
        for arch, store in (("x86_64", "i386"), ("aarch64", "arm")):
            name = f"qemu-{arch}-softmmu"
            library = self.utm / "Frameworks" / (name + ".framework") / name
            library.parent.mkdir(parents=True)
            library.touch()
            code = self.resources / f"edk2-{arch}-code.fd"
            variables = self.resources / f"edk2-{store}-vars.fd"
            code.touch()
            variables.touch()
            if arch == "x86_64":
                # Single-pair work defaults to the local reference kit.
                # The combined runner supplies UTM's pair explicitly.
                with self.assertRaisesRegex(ValueError, "firmware"):
                    engine.resolve(arch, self.root)
                code = self.local / code.name
                variables = self.local / variables.name
                code.touch()
                variables.touch()
            with redirect_stdout(StringIO()):
                wrapper, resources, firmware, template = engine.resolve(arch, self.root)
            self.assertEqual(wrapper.read_text().strip(), name)
            self.assertEqual((resources, firmware, template), (self.resources, code, variables))
            if arch == "x86_64":
                continue
            (self.local / code.name).touch()
            with self.assertRaisesRegex(ValueError, "vars"):
                engine.resolve(arch, self.root)

    def test_missing_engine_names_the_target_setting(self):
        self.resources.rmdir()
        firmware = self.root / "firmware.fd"
        firmware.touch()
        with self.assertRaisesRegex(ValueError, "QEMU_AARCH64"):
            engine.resolve("aarch64", self.root, code=firmware, variables=firmware)


if __name__ == "__main__":
    unittest.main()
