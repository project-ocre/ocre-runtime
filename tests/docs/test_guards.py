#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Test docs/guards.py, which takes the text for one of the readers. Check docs/contributing/RenderDocs.md."""

import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "docs"))

from guards import select  # noqa: E402


class SelectTest(unittest.TestCase):
    def test_text(self):
        text = """All

<!-- only: nuttx, zephyr -->

Block

<!-- end -->

- Line <!-- only: daemon -->

| Option | Linux | Zephyr <!-- only: zephyr --> |
|--------|-------|--------|
| `-a` | One | Yes |
| `-b` | Two | Yes <!-- only: zephyr --> |

This works on Linux<!-- only: nuttx --> and NuttX<!-- end -->."""
        self.assertEqual("""All

- Line

| Option | Linux |
|--------|-------|
| `-a` | One |

This works on Linux.""", select(text, "daemon"))
        self.assertIn("Block", select(text, "zephyr"))
        self.assertIn("| `-b` | Two | Yes |", select(text, "zephyr"))
        self.assertIn("This works on Linux and NuttX.", select(text, "nuttx"))

    def test_wrong_markers(self):
        for line in ("<!-- only daemon -->", "<!--only: daemon-->", "<!-- Only: daemon -->", "<!--  only: daemon -->",
                     "<!-- only: daemon", "<!-- END -->", "<!--end-->",
                     # The first one is right, and the second one is not
                     "Text<!-- only: daemon --> more<!--end-->",
                     "Text<!-- only: daemon --> more<!-- end --> and<!-- only zephyr --> more"):
            with self.subTest(line), self.assertRaisesRegex(ValueError, "line 2: wrong marker"):
                select(f"Text\n{line}", "daemon")

    def test_other_errors(self):
        for text, message in (
                ("<!-- only: linux -->\nText\n<!-- end -->", "unknown name"),
                ("<!-- only: daemon -->\nText", "a marker without its end"),
                ("Text\n<!-- end -->", "an end without a beginning"),
        ):
            with self.subTest(text), self.assertRaisesRegex(ValueError, message):
                select(text, "daemon")

    def test_other_comments(self):
        for text in ("<!-- a comment, only for the readers of the file -->", "<!-- ending -->",
                     "```md\n<!-- only daemon -->\n```"):
            with self.subTest(text):
                self.assertEqual(text, select(text, "daemon"))


if __name__ == "__main__":
    unittest.main()
