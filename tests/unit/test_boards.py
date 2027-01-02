#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Test the script that reads the list of the unit tests: each mistake has to be found.

Usage: test_boards.py
"""

import json
import os
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

import boards
import unit_tests
from unit_tests import LINUX, NUTTX, SYSTEMS, ZEPHYR, Test

MAIN = "int main(void)\n{\n\tUNITY_BEGIN();\n%s\treturn UNITY_END();\n}\n"


class List(unittest.TestCase):
    def setUp(self):
        self.root = pathlib.Path(
            self.enterContext(tempfile.TemporaryDirectory()))
        self.write("tests/unit/ocre/one.c", MAIN % "\tRUN_TEST(test_one);\n")
        self.write("src/one.c", "")
        self.write("tests/unit/common/board_wrap.c",
                   "#define REPLACED_write(FUNCTION) ...\n")

    def write(self, name, text):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")

    def check(self, *expected, tests=None, **values):
        """Each problem has to have one of the texts, and there are no others"""
        found = boards.problems(
            tests or [Test("one", "ocre/one.c", **values)], self.root)
        self.assertEqual(len(expected), len(found), found)
        for text, problem in zip(expected, found):
            self.assertIn(text, problem)

    def test_no_mistake(self):
        self.check()
        self.check(sources=("src/one.c",))
        self.check(only=(LINUX,), why="A board has no users")
        self.check(only=(LINUX, ZEPHYR), code="src/one.c")

    def test_exception_without_a_reason(self):
        self.check(
            "one: it does not run on all the systems, so it needs a reason", only=(LINUX,))
        self.check("so it needs a reason", only=(LINUX, NUTTX), why=" ")
        self.check("'todo' is no reason", only=(LINUX,), why="todo")
        self.check("so it needs a reason", only=(LINUX,),
                   why="A board has no users", code="src/one.c")

    def test_reason_without_an_exception(self):
        self.check("so it needs no reason", why="A board has no users")
        self.check("so it needs no reason", code="src/one.c")

    def test_wrong_systems(self):
        self.check("only can have linux, nuttx, zephyr",
                   only=("windows",), why="A board has no users")
        self.check("only can have linux, nuttx, zephyr",
                   only=(), why="A board has no users")

    def test_missing_files(self):
        self.check("there is no file tests/unit/ocre/two.c",
                   "nobody runs this test", tests=[Test("one", "ocre/two.c")])
        for name in ("sources", "linux_sources", "board_sources"):
            self.check("one: there is no file src/two.c",
                       **{name: ("src/two.c",)})
        self.check("one: there is no file src/two.c",
                   only=(LINUX,), code="src/two.c")

    def test_wrong_names(self):
        self.check("'one' is there twice", tests=[
                   Test("one", "ocre/one.c")] * 2)
        self.check("the name can only have", tests=[Test("One", "ocre/one.c")])

    def test_replaced_functions(self):
        self.check(replaces=("write",))
        self.check("board_wrap.c: add a line for read()",
                   replaces=("write", "read"))
        self.check(replaces=("read",), only=(
            LINUX,), why="A board has no users")

    def test_not_in_the_list(self):
        self.write("tests/unit/vfs/two.c", MAIN % "")
        self.check(
            "tests/unit/vfs/two.c: nobody runs this test. Add it to tests/unit/unit_tests.py")

        # With another form of main()
        text = (MAIN % "").replace("int main", "int\nmain ")
        self.write("tests/unit/vfs/two.c", text)
        self.check("two.c: nobody runs this test")
        self.write("tests/unit/vfs/two.c", text.replace("\tUNITY_BEGIN();\n",
                                                        "\tUNITY_BEGIN();\n#ifdef A\n\treturn 1;\n#endif\n"))
        self.check("two.c: nobody runs this test",
                   "two.c:6: main() does not end")

        # This is no test
        self.write("tests/unit/vfs/two.c", "int main(void)\n{\n}\n")
        self.check()

    def test_hidden_exceptions(self):
        for condition in ("#ifndef __ZEPHYR__", "#ifdef __linux__", "#if !defined(__NuttX__) && A", "#if A\n#endif\n"
                          "# ifdef OCRE_TEST_BOARD_DIRECTORY\n#else", "#ifdef __ZEPHYR__\n#ifdef A"):
            end = "#endif\n" * \
                (len(re.findall("# *if", condition)) - condition.count("#endif"))
            self.write("tests/unit/ocre/one.c",
                       MAIN % f"\tRUN_TEST(test_a);\n{condition}\n\tRUN_TEST(test_b);\n{end}\tRUN_TEST(test_c);\n")
            with self.subTest(condition):
                self.check("this test does not run everywhere")

    def test_hidden_exceptions_without_a_system(self):
        """An option of the firmware is also different on the systems, and an option of the test is not"""
        for condition in ("#ifdef CASE_ONE", "#ifndef CASE_ONE", "#if defined(CASE_ONE) || !defined(CASE_TWO)"):
            self.write("tests/unit/ocre/one.c", MAIN %
                       f"{condition}\n\tRUN_TEST(test_a);\n#endif\n")
            with self.subTest(condition):
                self.check("this test does not run everywhere")
                self.check(options=("CASE_ONE", "CASE_TWO=1"))
        self.check("this test does not run everywhere",
                   options=("CASE_ONE",))
        # It is enough if one of the tests with this file has the option
        self.check(tests=[Test("one", "ocre/one.c", options=("CASE_ONE", "CASE_TWO")),
                          Test("two", "ocre/one.c")])
        self.write("tests/unit/ocre/one.c", MAIN %
                   "#if 0\n\tRUN_TEST(test_a);\n#endif\n")
        self.check("this test does not run everywhere", options=("CASE_ONE",))

    def test_other_forms_of_a_condition(self):
        for text in ("#if defined(CASE_ONE) || \\\n\tdefined(__NuttX__)\n\tRUN_TEST(test_a);\n#endif\n",
                     "#ifdef __NuttX__\n\n\tRUN_TEST (test_a);\n#endif\n",
                     "#ifdef __NuttX__ /* Two\n\tlines */\n\tRUN_TEST(test_a);\n#endif\n"):
            with self.subTest(text):
                self.write("tests/unit/ocre/one.c", MAIN % text)
                self.check("one.c:6: this test does not run everywhere",
                           options=("CASE_ONE",))
        for text in ("#ifdef CASE_ONE /* The same everywhere */\n\tRUN_TEST(test_a);\n#endif\n",
                     "#ifdef __NuttX__\n\t/* RUN_TEST(test_a); */\n\t// RUN_TEST(test_a);\n#endif\n",
                     '\tputs("/*");\n#ifdef CASE_ONE\n\tRUN_TEST(test_a);\n#endif\n\tputs("*/");\n'):
            with self.subTest(text):
                self.write("tests/unit/ocre/one.c", MAIN % text)
                self.check(options=("CASE_ONE",))

    def test_early_end(self):
        """The cases after it do not run"""
        text = "#ifdef __ZEPHYR__\n\treturn UNITY_END();\n#endif\n\tRUN_TEST(test_a);\n"
        self.write("tests/unit/ocre/one.c", MAIN % text)
        self.check("one.c:5: main() does not end at the same place everywhere")
        self.write("tests/unit/ocre/one.c", MAIN %
                   text.replace("__ZEPHYR__", "CASE_ONE"))
        self.check(options=("CASE_ONE",))
        # In another function, it is a part of the test
        self.write("tests/unit/ocre/one.c",
                   f"static int a(void)\n{{\n{text.splitlines()[0]}\n\treturn 1;\n#endif\n}}\n" + MAIN % "")
        self.check()

    def test_skipped_tests(self):
        text = '#else\nSKIPPED_TEST(test_a, "It has "\n\t     "no pipes")\nSKIPPED_TEST(test_b, "No \\"users\\"")\n'
        self.assertEqual([("test_a", "It has no pipes"), ("test_b",
                         'No \\"users\\"')], list(boards.skipped_tests(text)))

    def test_known_bugs(self):
        text = ('static void test_a(void)\n{\n}\n\nstatic void test_b(void)\n{\n#ifdef __NuttX__\n'
                '\tKNOWN_BUG("It is (still) open");\n#endif\n}\n')
        self.assertEqual([("test_b", "It is (still) open")],
                         list(boards.known_bugs(text)))


class Firmware(unittest.TestCase):
    """The code under test is now also in a firmware, and the test does not run there"""
    TESTS = (Test("both", "a.c", only=(LINUX,), code="src/vfs/vfs.c"),
             Test("nuttx", "b.c", only=(LINUX, NUTTX), code="src/shell/shell.c"),
             Test("text", "c.c", only=(LINUX,), why="A board has no users"),
             Test("all", "d.c"))

    def check(self, system, files, *names):
        found = boards.build_problems(self.TESTS, system, set(files))
        self.assertEqual(len(names), len(found), found)
        for name, problem in zip(names, found):
            self.assertIn(f"The firmware for {system} now has", problem)
            self.assertIn(f"'{name}' has to run there too", problem)

    def test_files(self):
        for system in (NUTTX, ZEPHYR):
            self.check(system, ["src/ocre/ocre.c"])
            self.check(system, ["src/ocre/ocre.c", "src/vfs/vfs.c"], "both")
        self.check(NUTTX, ["src/shell/shell.c"])
        self.check(ZEPHYR, ["src/shell/shell.c"], "nuttx")

    def test_wrong_directory(self):
        self.assertEqual(["There is no firmware with Ocre for zephyr"],
                         boards.build_problems(self.TESTS, ZEPHYR, set()))

    def test_zephyr(self):
        directory = pathlib.Path(
            self.enterContext(tempfile.TemporaryDirectory()))
        commands = [{"file": f"{boards.ROOT}/{file}", "output": output} for file, output in (
            ("src/platform/zephyr/../posix/log.c",
             "CMakeFiles/OcrePlatform.dir/log.c.obj"),
            ("src/vfs/vfs.c", "app/CMakeFiles/unit_test_vfs_mmio.dir/vfs.c.obj"),
            ("tests/system/unit.c", "app/unit.c.obj"))] + [{"file": "/zephyr/src/main.c", "output": "main.c.obj"}]
        (directory / "compile_commands.json").write_text(json.dumps(commands), encoding="utf-8")
        self.assertEqual({"src/platform/posix/log.c"},
                         boards.built_files(ZEPHYR, directory))

    def test_nuttx(self):
        directory = pathlib.Path(
            self.enterContext(tempfile.TemporaryDirectory()))
        for name in ("src/vfs/vfs.c.home.build.o", "src/vfs/watch.c", "tests/unit/vfs/null.c.home.build.o"):
            path = directory / "apps/system/ocre/ocre" / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.touch()
        self.assertEqual({"src/vfs/vfs.c"},
                         boards.built_files(NUTTX, directory))


class Builds(unittest.TestCase):
    """What the builds get"""
    TESTS = (Test("one", "ocre/one.c", sources=("src/a.c",), linux_sources=("src/linux.c",), board_sources=("src/b.c",),
                  options=('TEXT="a b"',), replaces=("write", "readdir")),)

    def test_cmake(self):
        linux = boards.make_cmake(self.TESTS, LINUX)
        self.assertIn(f"{boards.ROOT}/src/linux.c", linux)
        self.assertNotIn("/src/b.c", linux)
        zephyr = boards.make_cmake(self.TESTS, ZEPHYR)
        self.assertIn(f"{boards.ROOT}/src/b.c", zephyr)
        self.assertNotIn("/src/linux.c", zephyr)
        self.assertIn("[==[-Wl,--wrap=write]==]", zephyr)
        self.assertIn('[==[TEXT="a b"]==]', zephyr)

    def test_makefile(self):
        makefile = boards.make_makefile(self.TESTS)
        for text in ("unit/one/2-b.o: $(OCRE)/src/b.c generated/unit_tests.mk", "unit/one.o: unit/one/0-one.o unit/one/1-a.o unit/one/2-b.o",
                     "'-DTEXT=\"a b\"'", "--redefine-sym=main=one_main", "--keep-global-symbol=one_wrap_write",
                     "--redefine-sym=__real_write=__real___wrap_write"):
            self.assertIn(text, makefile)
        self.assertNotIn("src/linux.c", makefile)

    def test_names_of_nuttx(self):
        # Only the system calls have another name there
        options = boards.linker_options(self.TESTS, NUTTX)
        self.assertIn("--wrap=__wrap_write", options)
        self.assertIn("--wrap=readdir", options)
        self.assertIn("--wrap=write",
                      boards.linker_options(self.TESTS, ZEPHYR))

    def test_only_some_tests(self):
        def choose(names, system):
            with mock.patch.dict(os.environ, {"OCRE_UNIT_TESTS": names}):
                return [test.name for test in boards.chosen_tests(system)]

        self.assertEqual(["store", "vfs_null"],
                         sorted(choose("vfs_null store", LINUX)))
        self.assertIn("vfs_null", choose("", ZEPHYR))
        for name, system in (("missing", LINUX), ("store", ZEPHYR)):
            with self.subTest(name), self.assertRaises(SystemExit):
                choose(f"vfs_null {name}", system)

    def test_program(self):
        directory = pathlib.Path(
            self.enterContext(tempfile.TemporaryDirectory()))

        def run(*arguments):
            return subprocess.run([sys.executable, boards.__file__, *map(str, arguments)], capture_output=True, text=True,
                                  check=False)

        for system in SYSTEMS:
            self.assertEqual(
                0, run("generate", system, directory / system).returncode)
        self.assertEqual({"linux/unit_tests.cmake", "nuttx/unit_tests.h", "nuttx/unit_tests.mk", "zephyr/unit_tests.cmake",
                          "zephyr/unit_tests.h"}, {str(path.relative_to(directory)) for path in directory.rglob("*.*")})
        self.assertEqual(0, run("check").returncode)
        self.assertNotEqual(0, run("check-build", NUTTX, directory).returncode)
        self.assertEqual(2, run("generate", "windows", directory).returncode)
        self.assertEqual(2, run().returncode)

        exceptions = run("exceptions").stdout
        for test in unit_tests.TESTS:
            shown = f"\n{test.name}: only " in f"\n{exceptions}"
            self.assertEqual(set(test.only) != set(SYSTEMS), shown, test.name)


if __name__ == "__main__":
    unittest.main()
