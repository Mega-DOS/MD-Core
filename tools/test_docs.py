"""tools/test_docs.py  |  Keep the reading paths through MD-Core usable.

Check the relative Markdown links and heading fragments used in this
repository. No network or guest required. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

import os
from pathlib import Path
import re
import unittest
from urllib.parse import unquote, urlsplit

ROOT = Path(__file__).resolve().parents[1]


def headings(page):
    # Our links point to simple, unique GitHub-style Markdown headings.
    for title in re.findall(r"^#{1,6} (.+)$", page.read_text(), re.MULTILINE):
        yield re.sub(r"[^\w -]", "", title.lower()).replace(" ", "-")


def pages():
    # Skip the local toolchain and generated files before descending.
    for directory, folders, files in os.walk(ROOT):
        folders[:] = [name for name in folders if not name.startswith(".")]
        for name in files:
            if name.endswith(".md"):
                yield Path(directory) / name


class Documentation(unittest.TestCase):
    def test_reading_paths(self):
        for page in pages():
            for link in re.findall(r"\]\(([^)\s]+)\)", page.read_text()):
                url = urlsplit(link)
                if url.scheme or url.netloc:
                    continue
                with self.subTest(page=page.relative_to(ROOT), link=link):
                    target = (page.parent / unquote(url.path)).resolve() if url.path else page
                    self.assertTrue(target.is_relative_to(ROOT) and target.is_file())
                    if url.fragment:
                        self.assertIn(unquote(url.fragment), set(headings(target)))


if __name__ == "__main__":
    unittest.main()
