"""tools/test_build.py  |  Check call graphs before spending time booting a guest.

Small compiler excerpts exercise the assumptions in build.py. The build
also inspects our real C and assembly on every run. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

import unittest

from build import ROOT, bounds, calls, check_handoff


class StackChecks(unittest.TestCase):
    def test_shared_leaf_and_return_addresses(self):
        graph = {"start": {"one", "two"}, "one": {"leaf"}, "two": {"leaf"}, "leaf": set()}
        frames = {"start": 32, "one": 16, "two": 32, "leaf": 16}
        self.assertEqual(bounds(graph, frames)["start"], (96, "start -> two -> leaf"))

    def test_cycle_before_inlining(self):
        graph = calls("define void @a() {\n  call void @b()\n}\n"
                      "define void @b() {\n  call void @a()\n}", True)
        with self.assertRaisesRegex(ValueError, "Cycle"):
            bounds(graph, dict.fromkeys(graph, 0))

    def test_font_label_has_no_stack_frame(self):
        code = ".text\na: # @a\n\tcallq\tdraw\n.section\t.rdata,\"dr\"\nfont: # @font\n\t.zero 9"
        self.assertEqual(calls(code, False), {"a": {"draw"}})

    def test_unknown_helper(self):
        graph = calls("a: # @a\n\tcallq\tmissing", False)
        with self.assertRaisesRegex(ValueError, "missing"):
            bounds(graph, {"a": 32})

    def test_handoff_has_one_terminal_jump(self):
        source = (ROOT / "hal/handoff.S").read_text()
        check_handoff(source)
        for edit in ("call *%rcx", "jmp *%rdx", "push %rax\n    jmp *%rcx", ".byte 0xc3"):
            with self.assertRaisesRegex(ValueError, "raw handoff"):
                check_handoff(source.replace("jmp *%rcx", edit))

    def test_unknown_target(self):
        for code in ("\tcallq\t*%rax", "\tjmp\t*%rdx", "\tjmp\ttail"):
            with self.assertRaises(ValueError):
                calls("a: # @a\n" + code, False)
        with self.assertRaises(ValueError):
            calls("define void @a() {\n  call void %0()\n}", True)


if __name__ == "__main__":
    unittest.main()
