"""tools/test_docs.py  |  Keep the reading paths through MD-Core usable.

Check the relative Markdown links and heading fragments used in this
repository. No network or guest required. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

import os
from pathlib import Path
import re
import unittest
from tempfile import TemporaryDirectory
from urllib.parse import unquote, urlsplit

ROOT = Path(__file__).resolve().parents[1]


def headings(page):
    # Directory indexes keep the old GitHub fragments next to the new links.
    text = page.read_text()
    yield from re.findall(r'<a name="([a-z0-9-]+)"></a>', text)
    # The remaining links point to simple, unique Markdown headings.
    for title in re.findall(r"^#{1,6} (.+)$", text, re.MULTILINE):
        yield re.sub(r"[^\w -]", "", title.lower()).replace(" ", "-")


def files_under(root):
    # Skip the local toolchain and generated files before descending.
    for directory, folders, files in os.walk(root):
        folders[:] = [name for name in folders if not name.startswith(".")]
        for name in files:
            yield Path(directory) / name


def local_links(page, text, *, ownership=False):
    # Preserve the ordinary check for image targets as well.
    pattern = r"(?<!!)\[[^\]\n]*\]\(([^)\s]+)\)" if ownership else r"\]\(([^)\s]+)\)"
    for link in re.findall(pattern, text):
        url = urlsplit(link)
        if not url.scheme and not url.netloc:
            target = (page.parent / unquote(url.path)).resolve() if url.path else page
            yield target, unquote(url.fragment)


def check_ownership(root):
    page = root / "CONTEXT-MAP.md"
    source = {".c", ".h", ".s", ".S", ".m", ".py"}
    components = {p.relative_to(root).parts[0] for p in files_under(root)
                  if p.parent != root and p.suffix in source}
    # A later walkthrough can mention a component without saying who owns it.
    heading = "## Where code belongs"
    lines = []
    inside = False
    fence = None
    text = re.sub(r"<!--.*?-->", "", page.read_text(), flags=re.S)
    for line in text.splitlines():
        if fence:
            if line.strip() == fence:
                fence = None
            continue
        if marker := re.match(r"^ {0,3}(`{3,}|~{3,})", line):
            fence = marker[1]
            continue
        if line.startswith(("# ", "## ")):
            inside = line.rstrip() == heading
        elif inside:
            # A literal example inside a code span is not a clickable link.
            lines.append(re.sub(r"(`+).*?\1", "", line))
    owners = {target.relative_to(root).parts[0] for target, _ in local_links(page, "\n".join(lines), ownership=True)
              if target.is_relative_to(root) and target.is_file()}
    missing = sorted(components - owners)
    if missing:
        raise AssertionError(f"Missing {', '.join(missing)} in CONTEXT-MAP.md under {heading}")


def check_links(root):
    failures = []
    for page in files_under(root):
        if page.suffix != ".md":
            continue
        for target, fragment in local_links(page, page.read_text()):
            if (not target.is_relative_to(root) or not target.is_file()
                    or (fragment and fragment not in headings(target))):
                failures.append(f"{page.relative_to(root)} links to {target}#{fragment}")
    if failures:
        raise AssertionError("\n".join(failures))


class Documentation(unittest.TestCase):
    def test_old_section_links_follow_named_anchors(self):
        with TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            (root / "README.md").write_text("[Old guide](monitor.md#old-guide)\n")
            page = root / "monitor.md"
            page.write_text('# Monitor\n\n- <a name="old-guide"></a>[Guide](#monitor)\n')
            check_links(root)
            page.write_text("# Monitor\n")
            with self.assertRaisesRegex(AssertionError, "monitor.md#old-guide"):
                check_links(root)

    def test_component_ownership(self):
        check_ownership(ROOT)

    def test_reading_paths(self):
        check_links(ROOT)


class OwnershipExamples(unittest.TestCase):
    def test_component_needs_a_link_in_its_own_right(self):
        with TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            for path in ("sound/src/mixer.c", "notes/intro.md", ".build/tools/cc.py",
                         "notes/.local/scratch.S"):
                file = root / path
                file.parent.mkdir(parents=True, exist_ok=True)
                file.touch()
            page = root / "CONTEXT-MAP.md"
            link = "[Mixer](sound/src/mixer.c)"
            page.write_text(f"## Where code belongs\n```text\n{link}\n```\n"
                            f"## Reading order\n{link}\n")
            with self.assertRaisesRegex(AssertionError, "sound.*Where code belongs"):
                check_ownership(root)
            for example in (f"`{link}`", f"<!--\n{link}\n-->", f"## Follow two commands on Q35\n{link}"):
                page.write_text(f"## Where code belongs\n{example}\n")
                with self.assertRaisesRegex(AssertionError, "sound.*Where code belongs"):
                    check_ownership(root)
            page.write_text(f"## Where code belongs\n{link}\n### Shared\n{link}\n")
            check_ownership(root)
            page.write_text(f"## Where code belongs\n{link}\n[Old route](sound/missing.c)\n")
            check_ownership(root)
            with self.assertRaisesRegex(AssertionError, "sound/missing.c"):
                check_links(root)


if __name__ == "__main__":
    unittest.main()
