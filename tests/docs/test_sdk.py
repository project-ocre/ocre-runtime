#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Test docs/sdk.py, which takes the pages of the Ocre SDK. Check docs/contributing/RenderDocs.md."""

import pathlib
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "docs"))

from sdk import GITHUB, SDK_GITHUB, check_samples, read_sdk_page  # noqa: E402

OVERVIEW = """\
| Sample | Needs | Images |
|--------|-------|--------|
| [blink](blink.md) | `gpio` | `blink` |
| [messaging](messaging.md) | Nothing | `publisher`, `subscriber` |

| Sample | Needs |
|--------|-------|
| [mini](../../building/samples/mini.md) | `make` |
"""


class SdkTest(unittest.TestCase):
    """A small copy of the two repositories: two samples of the SDK, and one of src/samples"""

    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = pathlib.Path(directory.name).resolve()
        self.docs, self.sdk, self.firmware = (
            self.root / name for name in ("docs", "ocre-sdk", "src/samples"))

        self.write("ocre-sdk/CMakeLists.txt", "ocre_sample(samples/blink)\nocre_sample(samples/messaging/publisher)\n"
                   "ocre_sample(samples/messaging/subscriber)\nocre_sample(testing/cat)\n")
        self.write("ocre-sdk/README.md", "# SDK\n\n## On a board\n")
        self.write("ocre-sdk/docs/ocre-image.md", "# ocre-image\n")
        self.write("docs/using/cli/ocre-image.md",
                   f"[Page]({SDK_GITHUB}/docs/ocre-image.md)\n")
        for name in ("blink", "messaging"):
            self.write(f"ocre-sdk/samples/{name}/README.md", f"# {name}\n")
            self.write(f"ocre-sdk/samples/{name}/main.c", "int main;\n")
            self.write(f"docs/containers/samples/{name}.md",
                       f"[Page]({SDK_GITHUB}/samples/{name}/README.md)\n")
        self.write("src/samples/mini/main.c", "int main;\n")
        self.write("docs/building/samples/mini.md", "# mini\n")
        self.write("docs/containers/samples/README.md", OVERVIEW)

    def write(self, name, text):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")

    def read(self, text, page="containers/samples/blink"):
        """What a page becomes if this is its text in the SDK"""
        self.write("ocre-sdk/samples/blink/README.md", text)
        return read_sdk_page(self.docs, self.sdk, page)

    def check(self):
        return check_samples(self.docs, self.sdk, self.firmware)

    def test_links(self):
        for link, expected in (
                (f"[a]({GITHUB}/docs/using/Images.md#names)",
                 "[a](../../using/Images.md#names)"),
                (f"[a]({GITHUB}/docs/containers/ImageFormat.md)",
                 "[a](../ImageFormat.md)"),
                (f"[a]({GITHUB}/src/main.c)", f"[a]({GITHUB}/src/main.c)"),
                ("[a](https://example.com/b.md)",
                 "[a](https://example.com/b.md)"),
                ("[a](#run-it)", "[a](#run-it)"),
                ("[a](../messaging/README.md)", "[a](messaging.md)"),
                ("[a](../messaging/README.md#run-it)", "[a](messaging.md#run-it)"),
                ("[a](../../docs/ocre-image.md#push)",
                 "[a](../../using/cli/ocre-image.md#push)"),
                ("[`main.c`](main.c)",
                 f"[`main.c`]({SDK_GITHUB}/samples/blink/main.c)"),
                ("[a](../../README.md#on-a-board), [b](main.c)",
                 f"[a]({SDK_GITHUB}/README.md#on-a-board), [b]({SDK_GITHUB}/samples/blink/main.c)"),
                ("![A picture](main.c)",
                 "![A picture](../../../ocre-sdk/samples/blink/main.c)"),
        ):
            with self.subTest(link):
                self.assertEqual(expected, self.read(link))

    def test_code_is_not_changed(self):
        for text in ("```c\nlist[0](missing.c);\n```\n", "  ```\n  [a](missing.c)\n  ```\n", "`[a](missing.c)`",
                     "``a ` [b](missing.c)``", "```html\n<a href='missing.c'>\n```\n"):
            with self.subTest(text):
                self.assertEqual(text, self.read(text))
        # What comes after the code is a link again
        self.assertIn(f"]({SDK_GITHUB}/samples/blink/main.c)",
                      self.read("```\n[a](missing.c)\n```\n\n[b](main.c)\n"))

    def test_broken_links(self):
        for text, message in (
                ("[a](missing.c)", "there is no file missing.c"),
                ("![a](missing.png)", "there is no file missing.png"),
                ("[a](../messaging)", "there is no file ../messaging"),
                ("[a](../../../docs/README.md)",
                 "there is no file ../../../docs/README.md"),
                ("[a](../../README.md#missing)",
                 "there is no heading ../../README.md#missing"),
                ("<img src='page.png'>", "in Markdown"),
                ("[a](one.c) and [b](two.c)", "one.c, there is no file two.c"),
        ):
            with self.subTest(text), self.assertRaisesRegex(ValueError, message):
                self.read(text)

    def test_no_submodule(self):
        empty = self.root / "empty"
        empty.mkdir()
        with self.assertRaisesRegex(FileNotFoundError, "git submodule update --init ocre-sdk"):
            read_sdk_page(self.docs, empty, "containers/samples/blink")
        with self.assertRaisesRegex(FileNotFoundError, "git submodule update --init ocre-sdk"):
            check_samples(self.docs, empty, self.firmware)

    def test_samples(self):
        self.assertEqual([], self.check())

    def test_sample_without_page(self):
        self.write("ocre-sdk/samples/button/README.md", "# button\n")
        self.write("src/samples/demo/main.c", "int main;\n")
        errors = "\n".join(self.check())
        for message in ("samples/button has no page docs/containers/samples/button.md",
                        "README.md does not have containers/samples/button.md",
                        "samples/demo has no page docs/building/samples/demo.md",
                        "README.md does not have building/samples/demo.md"):
            self.assertIn(message, errors)

    def test_page_without_sample(self):
        self.write("docs/containers/samples/old.md",
                   f"[Page]({SDK_GITHUB}/samples/old/README.md)\n")
        self.write("docs/building/samples/old.md", "# old\n")
        self.write("docs/containers/samples/README.md",
                   OVERVIEW + "| [gone](gone.md) | Nothing |\n")
        errors = self.check()
        self.assertEqual(3, len(errors))
        for message in ("docs/containers/samples/old.md has no sample", "docs/building/samples/old.md has no sample",
                        "has containers/samples/gone.md, which is not a sample"):
            self.assertIn(message, "\n".join(errors))

    def test_wrong_images(self):
        self.write("docs/containers/samples/README.md",
                   OVERVIEW.replace(", `subscriber`", ""))
        self.assertEqual(["docs/containers/samples/README.md has other images for containers/samples/messaging.md than "
                          "publisher, subscriber"], self.check())

    def test_page_with_wrong_link(self):
        self.write("docs/containers/samples/blink.md",
                   f"[Page]({SDK_GITHUB}/samples/messaging/README.md)\n")
        self.assertEqual([f"docs/containers/samples/blink.md has no link to {SDK_GITHUB}/samples/blink/README.md"],
                         self.check())


if __name__ == "__main__":
    unittest.main()
