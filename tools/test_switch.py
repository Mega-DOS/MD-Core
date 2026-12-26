"""tools/test_switch.py | Check the stale tick assembly and stack proof.

The guard observes the exact board-preprocessed assembly contract used by
build.py. See docs/README.md for the supported x64 interrupt frames.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from pathlib import Path
import subprocess
import tempfile
import unittest

from build import check_switch
from ports import selected


ROOT = Path(__file__).resolve().parents[1]


class SwitchTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.assembly = Path(self.temp.name) / "switch.s"
        port = selected(q35_only=True)
        subprocess.run(port.cpu.compiler() + port.includes()
                       + ["-E", "-P", ROOT / "hal/switch.S", "-o", self.assembly],
                       check=True)

    def test_stale_tick_loads_discovered_eoi_pointer_and_preserves_rax(self):
        check_switch(self.assembly, 8192)

    def test_kernel_timer_path_has_its_own_stack_budget(self):
        # The user frame needs 176 bytes. The kernel stale tick needs at most
        # 63 bytes including worst alignment slack, so 176 is the bound.
        check_switch(self.assembly, 176)

    def test_stack_budget_rejects_kernel_timer_underflow(self):
        with self.assertRaisesRegex(ValueError, "stack usage"):
            check_switch(self.assembly, 175)


if __name__ == "__main__":
    unittest.main()
