#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Read the list of the unit tests, unit_tests.py, for the builds of Linux, NuttX and Zephyr.

Usage: boards.py generate SYSTEM DIRECTORY   What the build needs to know. Only writes the files that change.
       boards.py linker-options SYSTEM       The functions that the linker replaces in the whole firmware
       boards.py check                       Look for mistakes in the list and in the tests. CI runs it.
       boards.py check-build SYSTEM BUILD    Look for code in a firmware that the list says is not there
       boards.py exceptions                  Show everything that does not run on all the systems, and why

SYSTEM is linux, nuttx or zephyr. All of them fail if there is a mistake in the list.

With OCRE_UNIT_TESTS="name name", the first two only take these tests, to build and run them quickly on a board.
"""

import json
import os
import re
import shlex
import sys
from pathlib import Path

import unit_tests
from unit_tests import LINUX, NUTTX, SYSTEMS, ZEPHYR

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
LIST = "tests/unit/unit_tests.py"
BOARD_WRAP = "tests/unit/common/board_wrap.c"

# NuttX has already given other names to its system calls, to handle the signals: everybody calls __wrap_write(). So the
# linker has to replace this one. It is the same list as syscall/wrapsymbol.cmd of NuttX, with what the tests can need.
NUTTX_CALLS = """
    accept4 bind chmod clock_gettime clock_settime close connect dup dup2 eventfd fchmod fcntl fstat fsync ftruncate
    getpeername getsockname getsockopt ioctl kill link listen lseek lstat mkdir mmap nanosleep open pipe2 poll ppoll pread
    pthread_cancel pthread_detach pthread_join pthread_sigmask pwrite read readlink readv recv recvfrom recvmsg rename
    rmdir send sendmsg sendto setsockopt shutdown sigaction signal socket socketpair stat statfs symlink time unlink
    write writev""".split()

# Functions that a system does not have, or that Ocre does not call there. A test can still replace them for the others.
MISSING = {
    LINUX: ("zvfs_eventfd",),
    NUTTX: ("zvfs_eventfd",),
    ZEPHYR: ("accept4", "eventfd", "fallocate", "ocre_platform_is_terminal", "ocre_platform_read_available"),
}

MAIN = re.compile(r"^int\s+main\s*\(", re.M)
# A comment, or a text that could look like one
COMMENT = re.compile(
    r"""/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*'""", re.S)
CONTINUED = re.compile(r"(?:[^\n]*\\\n)+[^\n]*")


def unit_test_name(name):
    return re.fullmatch(r"[a-z][a-z0-9_]*", name)


def problems_of(test, root=ROOT):
    """What is wrong with one test of the list"""
    systems = set(test.only)
    if not unit_test_name(test.name):
        yield "the name can only have small letters, digits and _"
    for path in (f"tests/unit/{test.file}", *test.sources, *test.linux_sources, *test.board_sources,
                 *([test.code] if test.code else [])):
        if not (root / path).is_file():
            yield f"there is no file {path}"
    if not systems or systems - set(SYSTEMS):
        yield f"only can have {', '.join(SYSTEMS)}"
    if systems == set(SYSTEMS):
        if test.why or test.code:
            yield "it runs on all the systems, so it needs no reason"
    elif bool(test.why.strip()) == bool(test.code):
        yield ("it does not run on all the systems, so it needs a reason: either why, as text, or code, the file under "
               "test that the other systems do not build")
    elif test.why and len(test.why.split()) < 3:
        yield f"'{test.why}' is no reason that somebody else can understand"


def is_option(condition, options):
    """The options of a test are the same on all the systems, so a condition with only these hides nothing"""
    words = set(re.findall(r"[A-Za-z_]\w*", condition))
    words -= {"if", "ifdef", "ifndef", "elif", "else", "defined"}
    return bool(words) and words <= options


def simplify(text):
    """Without comments, and with each long directive on one line. The numbers of the lines stay the same."""
    text = COMMENT.sub(lambda match: match[0] if match[0][0] != "/" else " " +
                       "\n" * match[0].count("\n"), text)

    return CONTINUED.sub(lambda match: match[0].replace("\\\n", " ") + "\n" * match[0].count("\\\n"), text)


def conditions_of(text, options=frozenset()):
    """Each line that only some systems have, and that decides which cases run: the line, the condition, the problem"""
    conditions = []
    in_main = False
    # "int" can be on the line before
    text = MAIN.sub(lambda match: "\n" *
                    match[0].count("\n") + "int main(", simplify(text))
    for number, line in enumerate(text.splitlines(), 1):
        in_main = (in_main or line.startswith("int main(")) and line != "}"
        directive = re.match(
            r"\s*#\s*(ifdef|ifndef|if|elif|else|endif)\b(.*)", line)
        problem = None
        if directive and directive[1].startswith("if"):
            conditions.append(directive[1] + directive[2])
        elif directive and directive[1] == "endif":
            conditions = conditions[:-1]
        elif directive and conditions:
            conditions[-1] += f" ... {directive[1]}{directive[2]}"
        elif re.search(r"\bRUN_TEST\s*\(", line):
            problem = "this test does not run everywhere"
        elif in_main and re.search(r"\breturn\b", line):
            problem = "main() does not end at the same place everywhere"
        if problem:
            for condition in conditions:
                if not is_option(condition, options):
                    yield number, condition, problem
                    break


def problems(tests, root=ROOT):
    """All the mistakes, as text"""
    found = []
    names = [test.name for test in tests]
    found += [f"{LIST}: '{name}' is there twice" for name in sorted(
        {name for name in names if names.count(name) > 1})]
    found += [f"{LIST}: {test.name}: {problem}"
              for test in tests for problem in problems_of(test, root)]

    # Somebody who only builds the tests for Linux has to know this too
    wrap = (root / BOARD_WRAP).read_text(encoding="utf-8")
    found += [f"{BOARD_WRAP}: add a line for {function}(), which a test replaces on the boards"
              for function in functions_of(test for test in tests if set(test.only) != {LINUX})
              if f"#define REPLACED_{function}(" not in wrap]

    listed = {}
    for test in tests:
        listed.setdefault(f"tests/unit/{test.file}", set()).update(
            option.split("=")[0] for option in test.options)
    for path in sorted((root / "tests/unit").rglob("*.c")):
        name = str(path.relative_to(root))
        text = path.read_text(encoding="utf-8")
        if MAIN.search(text) and "UNITY_BEGIN" in text and name not in listed:
            found.append(f"{name}: nobody runs this test. Add it to {LIST}.")
        found += [f"{name}:{number}: {problem} ({condition}), and nobody sees it. Use SKIPPED_TEST() instead, with the "
                  "reason." for number, condition, problem in conditions_of(text, listed.get(name, set()))]
    return found


def built_files(system, build):
    """The sources of Ocre in a firmware, such as src/vfs/vfs.c, without the ones that only the tests build"""
    build = Path(build)
    if system == ZEPHYR:
        # The name of the source can have .. in it
        commands = json.loads(
            (build / "compile_commands.json").read_text(encoding="utf-8"))
        files = [(str(Path(command["file"]).resolve()), command.get("output", command.get("command", "")))
                 for command in commands]
        return {file[len(f"{ROOT}/"):] for file, output in files
                if file.startswith(f"{ROOT}/src/") and "/unit_test_" not in output}
    ocre = build / "apps/system/ocre/ocre"
    return {f"src/{path.relative_to(ocre / 'src')}".split(".c.")[0] + ".c" for path in (ocre / "src").rglob("*.c.*.o")}


def build_problems(tests, system, files):
    if not files:
        return [f"There is no firmware with Ocre for {system}"]
    return [f"The firmware for {system} now has {test.code}, so the unit test '{test.name}' has to run there too. Change "
            f"'only' in {LIST}." for test in tests if test.code in files and system not in test.only]


def sources_of(test, system):
    return [f"tests/unit/{test.file}", *test.sources,
            *(test.linux_sources if system == LINUX else test.board_sources)]


def replaces_of(test, system):
    return [function for function in test.replaces if function not in MISSING[system]]


def functions_of(tests, system=LINUX):
    return sorted({function for test in tests for function in replaces_of(test, system)})


def linker_names(system, function):
    """What the linker replaces, and the names of the new and of the real function"""
    symbol = function
    if system == NUTTX and function in NUTTX_CALLS:
        symbol = f"__wrap_{function}"
    return symbol, f"__wrap_{symbol}", f"__real_{symbol}"


def linker_options(tests, system):
    return [f"--wrap={linker_names(system, function)[0]}"
            for function in sorted({*unit_tests.REPLACED_FOR_ALL, *functions_of(tests, system)})]


def symbol_options(test, system):
    """For objcopy: each test is one object, and only these names are visible in the rest of the firmware"""
    names = {"main": "main", "setUp": "set_up", "tearDown": "tear_down"}
    for function in replaces_of(test, system):
        names[f"__wrap_{function}"] = f"wrap_{function}"
    options = [option for old, new in names.items()
               for option in (f"--redefine-sym={old}={test.name}_{new}", f"--keep-global-symbol={test.name}_{new}")]
    real = {f"__real_{function}": linker_names(system, function)[2]
            for function in replaces_of(test, system)}
    return options + [f"--redefine-sym={old}={new}" for old, new in real.items() if old != new]


def make_header(tests, system):
    """For tests/system/unit.c and common/board_wrap.c"""
    def macro(name, parts):
        return f"#define {name} \\\n" + " \\\n".join(f"\t{part}" for part in parts) + "\n\n"

    functions = functions_of(tests, system)
    text = f"/* Made by tests/unit/boards.py from {LIST} */\n\n"
    text += macro("UNIT_TESTS(TEST)", [f"TEST({test.name})" for test in tests])
    text += macro("UNIT_TEST_DATA(FILE)",
                  [f'FILE("{path}")' for path in unit_tests.DATA])
    text += macro("UNIT_TEST_FUNCTIONS(FUNCTION)",
                  [f"REPLACED_{function}(FUNCTION)" for function in functions])
    text += macro("UNIT_TEST_REPLACEMENTS(REPLACEMENT)",
                  [f"REPLACEMENT({test.name}, {function})" for test in tests
                   for function in replaces_of(test, system)])
    for function in functions:
        _, new, real = linker_names(system, function)
        text += f"#define NEW_{function} {new}\n#define REAL_{function} {real}\n"
    return text


def make_cmake(tests, system):
    """For Linux and for Zephyr: a list with the names, and lists with what each test has"""
    def variable(name, values):
        return f"set({name}" + "".join(f"\n    [==[{value}]==]" for value in values) + "\n)\n"

    text = f"# Made by tests/unit/boards.py from {LIST}\n\n"
    text += variable("OCRE_UNIT_TESTS", [test.name for test in tests])
    text += variable("OCRE_UNIT_TEST_INCLUDES",
                     [f"{ROOT}/{path}" for path in unit_tests.INCLUDES])
    text += variable("OCRE_UNIT_TEST_DATA",
                     [f"{ROOT}/{path}" for path in unit_tests.DATA])
    text += variable("OCRE_UNIT_TEST_HELPERS",
                     [f"{ROOT}/{path}" for path in helpers(system)])
    text += variable("OCRE_UNIT_TEST_LINKER_OPTIONS",
                     [f"-Wl,{option}" for option in linker_options(tests, system)])
    for test in tests:
        text += variable(f"OCRE_UNIT_TEST_{test.name}_DIRECTORY",
                         [str(Path(test.file).parent)])
        text += variable(f"OCRE_UNIT_TEST_{test.name}_SOURCES",
                         [f"{ROOT}/{path}" for path in sources_of(test, system)])
        text += variable(f"OCRE_UNIT_TEST_{test.name}_OPTIONS", test.options)
        text += variable(f"OCRE_UNIT_TEST_{test.name}_REPLACES",
                         replaces_of(test, system))
        text += variable(f"OCRE_UNIT_TEST_{test.name}_SYMBOLS",
                         symbol_options(test, system))
    return text


def make_makefile(tests):
    """For NuttX. $(OCRE) is the root of this repository there."""
    text = f"# Made by tests/unit/boards.py from {LIST}\n\n"
    text += "UNIT_HELPERS =" + \
        "".join(f" $(OCRE)/{path}" for path in helpers(NUTTX)) + "\n"
    text += "UNIT_INCLUDES =" + \
        "".join(f" $(OCRE)/{path}" for path in unit_tests.INCLUDES) + "\n"
    text += "UNIT_DATA =" + \
        "".join(f" $(OCRE)/{path}" for path in unit_tests.DATA) + "\n"
    text += "UNIT_OBJS =" + \
        "".join(f" unit/{test.name}.o" for test in tests) + "\n"
    parts = []
    for test in tests:
        # Two of the sources can have the same name
        objects = []
        for number, source in enumerate(sources_of(test, NUTTX)):
            objects.append(f"unit/{test.name}/{number}-{Path(source).stem}.o")
            options = " ".join(shlex.quote(
                f"-D{option}") if '"' in option else f"-D{option}" for option in test.options)
            # The options of the test are only in the file with this rule
            text += (f"\n{objects[-1]}: $(OCRE)/{source} generated/unit_tests.mk | context\n"
                     "\t$(Q) mkdir -p $(@D)\n"
                     f"\t$(call COMPILE,$<,$@,$(UNIT_CFLAGS) {options})\n")
        parts += objects
        text += (f"\nunit/{test.name}.o: {' '.join(objects)}\n"
                 "\t$(Q) $(LD) -r -o $@.all $^\n"
                 f"\t$(Q) $(OBJCOPY) {' '.join(symbol_options(test, NUTTX))} $@.all $@\n")
    return text + f"\nUNIT_PARTS = {' '.join(parts)}\n\n-include $(UNIT_PARTS:%=%.d)\n"


def helpers(system):
    return [] if system == LINUX else [*unit_tests.HELPERS, *unit_tests.HELPERS_FOR[system]]


def write_if_changed(path, text):
    if not path.is_file() or path.read_text(encoding="utf-8") != text:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")


def chosen_tests(system):
    names = os.environ.get("OCRE_UNIT_TESTS", "").split()
    for name in names:
        # Without this, a build for a wrong name would test nothing, and pass
        if name not in [test.name for test in unit_tests.TESTS if system in test.only]:
            sys.exit(f"OCRE_UNIT_TESTS: {system} has no test '{name}'")
    return [test for test in unit_tests.TESTS if system in test.only and (not names or test.name in names)]


def generate(system, directory):
    tests = chosen_tests(system)
    if system == NUTTX:
        write_if_changed(directory / "unit_tests.mk", make_makefile(tests))
    else:
        write_if_changed(directory / "unit_tests.cmake",
                         make_cmake(tests, system))
    if system != LINUX:
        write_if_changed(directory / "unit_tests.h",
                         make_header(tests, system))


def skipped_tests(text):
    """The name and the reason of each SKIPPED_TEST()"""
    for name, reason in re.findall(r'^SKIPPED_TEST\(\s*(\w+),\s*((?:"(?:[^"\\]|\\.)*"\s*)+)\)', text, re.M):
        yield name, "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', reason))


def known_bugs(text):
    """The name and the reason of each test that begins with KNOWN_BUG()"""
    name = None
    for line in text.splitlines():
        if match := re.match(r"static void (test_\w+)\(void\)", line):
            name = match[1]
        elif match := re.match(r'\s+KNOWN_BUG\("(.*)"\);', line):
            yield name, match[1]


def show_exceptions():
    for test in unit_tests.TESTS:
        if set(test.only) != set(SYSTEMS):
            print(f"{test.name}: only {', '.join(test.only)}: "
                  f"{test.why or f'the others do not build {test.code}'}")
    for path in sorted(HERE.rglob("*.c")):
        text = path.read_text(encoding="utf-8")
        for name, reason in skipped_tests(text):
            print(f"{path.relative_to(HERE)}: {name}(): {reason}")
        for name, reason in known_bugs(text):
            print(f"{path.relative_to(HERE)}: {name}(): known bug: {reason}")


def report(found):
    for problem in found:
        print(problem, file=sys.stderr)
    return 1 if found else 0


def main(arguments):
    command, *rest = arguments or [""]
    counts = {"generate": 2, "linker-options": 1,
              "check": 0, "check-build": 2, "exceptions": 0}
    if len(rest) != counts.get(command) or (rest and rest[0] not in SYSTEMS):
        print(__doc__, file=sys.stderr)
        return 2

    found = problems(unit_tests.TESTS)
    if found:
        return report(found)

    if command == "generate":
        generate(rest[0], Path(rest[1]))
    elif command == "linker-options":
        print(" ".join(linker_options(chosen_tests(rest[0]), rest[0])))
    elif command == "check-build":
        return report(build_problems(unit_tests.TESTS, rest[0], built_files(*rest)))
    elif command == "exceptions":
        show_exceptions()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
