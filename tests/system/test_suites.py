#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Test the script that checks where the test programs run: each one that is missing somewhere has to be found.

Usage: test_suites.py
"""

import pathlib
import shutil
import tempfile
import unittest

import suites

NUTTX = ".github/workflows/nuttx-systests.yml"
ZEPHYR = ".github/workflows/zephyr-systests.yml"
LINUX = "tests/system/posix/CMakeLists.txt"


class Suites(unittest.TestCase):
    """Each test changes a copy of the real files"""

    def setUp(self):
        self.root = pathlib.Path(
            self.enterContext(tempfile.TemporaryDirectory()))
        for name in (NUTTX, ZEPHYR, *(f"tests/system/{name}/CMakeLists.txt" for name in suites.DIRECTORIES.values())):
            self.copy(name)
        for path in (suites.ROOT / "tests/system").rglob("*.c"):
            self.copy(path.relative_to(suites.ROOT))

    def copy(self, name):
        target = self.root / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(suites.ROOT / name, target)

    def replace(self, name, old, new):
        path = self.root / name
        text = path.read_text(encoding="utf-8")
        self.assertIn(old, text)
        path.write_text(text.replace(old, new), encoding="utf-8")

    def check(self, *expected, skips=suites.SKIPS):
        """Each error has to have one of the texts, and there are no others"""
        found = suites.check(self.root, skips)
        self.assertEqual(len(expected), len(found), found)
        for text, error in zip(expected, found):
            self.assertIn(text, error)

    def test_no_mistake(self):
        self.check()

    def test_new_suite(self):
        """A new file runs nowhere yet"""
        (self.root /
         "tests/system/new.c").write_text("int main(void) { UNITY_BEGIN(); }")
        self.check(*(f"CI does not run 'new' on {place}" for place in (
            "linux", "linux-daemon", "linux-daemonless",
            "nuttx (sim)", "nuttx-client (sim)", "nuttx (qemu)", "nuttx-client (qemu)",
            "zephyr (sim)", "zephyr-client (sim)", "zephyr (qemu)", "zephyr-client (qemu)")))

    def test_new_suite_of_one_system(self):
        path = self.root / "tests/system/zephyr/new/main.c"
        path.parent.mkdir()
        path.write_text("int main(void) { UNITY_BEGIN(); }")
        self.assertIn("new", suites.find_suites(self.root))
        places = tuple(place for place in suites.PLACES if place != "zephyr")
        self.check("CI does not run 'new' on zephyr (sim)", "CI does not run 'new' on zephyr (qemu)",
                   skips=(*suites.SKIPS, ("new", places, "Only Zephyr has this")))

    def test_file_without_tests(self):
        (self.root /
         "tests/system/helper.c").write_text("int help(void) { return 0; }")
        self.check()

    def test_missing_on_linux(self):
        self.replace(LINUX, "        test_vfs.testpass\n", "")
        self.check("CI does not run 'vfs' on linux.")

    def test_in_a_comment_on_linux(self):
        self.replace(LINUX, "        test_vfs.testpass\n",
                     "        # test_vfs.testpass\n")
        self.check("CI does not run 'vfs' on linux.")

    def test_missing_on_nuttx(self):
        self.replace(NUTTX, " vfs programs", " programs")
        self.check("CI does not run 'vfs' on nuttx (sim)",
                   "CI does not run 'vfs' on nuttx (qemu)")

    def test_missing_client_on_nuttx(self):
        self.replace(NUTTX, " client_container", "")
        self.check("CI does not run 'container' on nuttx-client (sim)",
                   "CI does not run 'container' on nuttx-client (qemu)")

    def test_missing_on_a_board_of_nuttx(self):
        self.replace(NUTTX, "- board: qemu-armv7a # QEMU\n",
                     "# - board: qemu-armv7a\n")
        self.check("CI does not run 'cli' on nuttx-client (qemu)")

    def test_missing_on_zephyr(self):
        self.replace(ZEPHYR, "- context input_output shell vfs",
                     "- context input_output vfs # shell")
        self.check("CI does not run 'shell' on zephyr (sim)",
                   "CI does not run 'shell' on zephyr (qemu)")

    def test_missing_board_of_zephyr(self):
        self.replace(ZEPHYR, "          - mps2/an521/cpu0 # QEMU\n", "")
        self.check("There is no suite at all on zephyr (qemu)")
        self.assertIn("zephyr-systests.yml", suites.check(self.root)[0])

    def test_other_form(self):
        """It is right for GitHub, but not for the script"""
        self.replace(NUTTX, "suites: ", "programs: ")
        self.check("There is no suite at all on nuttx (sim). Maybe suites.py does not understand the form of "
                   "nuttx-systests.yml", "There is no suite at all on nuttx (qemu)")
        self.replace(LINUX, "add_custom_target(run-systests",
                     "add_custom_target(systests")
        self.assertIn("There is no suite at all on linux. Maybe suites.py does not understand the form of "
                      "tests/system/posix/CMakeLists.txt anymore.", suites.check(self.root))

    def test_hidden_in_a_workflow(self):
        for name in (NUTTX, ZEPHYR):
            for line in ("        exclude:\n          - board: sim\n", "    if: false\n", "      - if: ${{ false }}\n"):
                path = self.root / name
                text = path.read_text(encoding="utf-8")
                path.write_text(text + line, encoding="utf-8")
                with self.subTest(name + line):
                    self.check("could hide a suite")
                    self.assertIn(pathlib.Path(name).name,
                                  suites.check(self.root)[0])
                path.write_text(text, encoding="utf-8")

    def test_condition_around_a_case(self):
        path = self.root / "tests/system/lib.c"
        text = path.read_text(encoding="utf-8")
        case = "\tRUN_TEST(test_x);\n"

        for condition in ("#ifdef __ZEPHYR__\n", "#ifndef __ZEPHYR__\n", "#if A && B\n", "  # if A\n", "#ifdef A\n#else\n",
                          "#if A\n#elif B\n", "#ifdef A\n#ifdef B\n#endif\n"):
            with self.subTest(condition):
                path.write_text(
                    f"{text}{condition}{case}#endif\n", encoding="utf-8")
                self.check("tests/system/lib.c:")
                self.assertIn(condition.splitlines()[0].strip(),
                              suites.check(self.root)[0])

        # Before and after one, and in another directory
        path.write_text(
            f"{text}{case}#ifdef A\n#endif\n{case}", encoding="utf-8")
        self.check()
        (self.root / "tests/system/zephyr/shell/other.c").write_text(
            f"#ifdef A\n{case}#endif\n", encoding="utf-8")
        self.check("tests/system/zephyr/shell/other.c:2:")

    def test_command_line_is_missing(self):
        self.replace(ZEPHYR, "cli/test_cli.py", "cli/other.py")
        self.check("CI does not run 'cli' on zephyr-client (sim)",
                   "CI does not run 'cli' on zephyr-client (qemu)")

    def test_old_exception(self):
        """It runs there now"""
        skips = (*suites.SKIPS, ("vfs", ("zephyr",), "Zephyr has no files"))
        self.check("'vfs' runs on zephyr (sim), so remove it",
                   "'vfs' runs on zephyr (qemu), so remove it", skips=skips)

    def test_wrong_exceptions(self):
        self.check("there is no suite 'old'", skips=(
            *suites.SKIPS, ("old", ("linux",), "It was removed")))
        name, places, _ = suites.SKIPS[0]
        self.check(f"'{name}' needs a reason", skips=(
            (name, places, " "), *suites.SKIPS[1:]))
        self.check(f"'{name}' is there twice for {places[0]}", skips=(
            *suites.SKIPS, (name, places[:1], "Again")))

    def test_list(self):
        """The scripts only get what runs there"""
        names = suites.list_suites(self.root, "nuttx")
        self.assertIn("programs", names)
        self.assertIn("client_context", names)
        self.assertNotIn("shell", names)
        self.assertNotIn("client_vfs", names)
        self.assertEqual(sorted(names), sorted(set(names)))
        self.assertIn("shell", suites.list_suites(self.root, "zephyr"))

    def test_arguments(self):
        for arguments in ([], ["list"], ["list", "windows"], ["check", "all"]):
            self.assertEqual(2, suites.main(arguments))


if __name__ == "__main__":
    unittest.main()
