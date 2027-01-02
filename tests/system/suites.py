#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Each test program of this directory runs everywhere, unless there is a reason in this file.

Usage:
  suites.py check        Is each of them started by CI, in all the places?
  suites.py list PLACE   Their names, for a script

Check docs/contributing/tests/SystemTests.md.
"""

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

# The library, the daemon with its client, and the daemonless program
LINUX = ("linux", "linux-daemon", "linux-daemonless")
# The same program, with the library or with the client of ocred
NUTTX = ("nuttx", "nuttx-client")
ZEPHYR = ("zephyr", "zephyr-client")
CLIENTS = ("linux-daemon", "linux-daemonless", "nuttx-client", "zephyr-client")
PLACES = LINUX + NUTTX + ZEPHYR

# What does not run, where, and why
SKIPS = (
    ("lib", CLIENTS, "These functions are only in the library"),
    ("ocre", CLIENTS, "These functions are only in the library"),
    ("vfs", CLIENTS, "The containers and their files are in the same code. The command line tests check its options."),
    ("unit", LINUX, "There, each unit test is a program of its own. Check tests/unit/CMakeLists.txt."),
    ("unit", ("nuttx-client", "zephyr-client"),
     "They test the code of the client too"),
    ("context", ("zephyr-client",),
     "Only the shell of the firmware uses this client. The suite shell tests it."),
    ("container", ("zephyr-client",), "As context"),
    ("input_output", ("zephyr-client",), "As context"),

    ("ocred", ("linux", "linux-daemonless"), "It is about the daemon"),
    ("ocred", NUTTX + ZEPHYR,
     "It starts and kills processes, and has several users. A board has neither."),
    ("daemonless", ("linux", "linux-daemon"),
     "It is about the daemonless program"),
    ("daemonless", NUTTX + ZEPHYR, "There is no daemonless mode without processes"),
    ("programs", LINUX + ZEPHYR,
     "Only on NuttX, several programs have the same variables"),
    ("programs", ("nuttx-client",), "The variables are the ones of the library"),
    ("download", LINUX + ZEPHYR,
     "It is for src/platform/nuttx/download.c. The unit tests have one for each of the others."),
    ("download", ("nuttx-client",), "It does not use any container"),
    ("shell", LINUX + NUTTX,
     "It is for the shell of Zephyr. The others start a program for each command."),
    ("shell", ("zephyr-client",), "It uses the client already"),
    ("docs", ("linux-daemon", "linux-daemonless") + NUTTX + ZEPHYR,
     "It compiles applications for this computer. The command line tests run the other examples everywhere."),
    ("install", ("linux-daemon", "linux-daemonless") +
     NUTTX + ZEPHYR, "Only Linux has 'make install'"),
    ("samples", ("linux-daemon", "linux-daemonless") + NUTTX + ZEPHYR,
     "It gives the samples a wrong directory. On a board, it is a part of the firmware."),

    ("cli", ("linux",), "The library has no command"),
    ("cli", ("nuttx", "zephyr"), "The command always uses the client"),
)

DIRECTORIES = {"linux": "posix", "linux-daemon": "posix-ipc",
               "linux-daemonless": "posix-daemonless"}
WORKFLOWS = {"nuttx": "nuttx-systests.yml", "zephyr": "zephyr-systests.yml"}

# What would hide a suite from the functions below
HIDDEN = re.compile(
    r"^[ -]*(exclude:|if: *(?:\$\{\{ *)?false\b)", re.MULTILINE)


def find_suites(root):
    """The names of the programs with tests, from their files"""
    found = set()

    for path in sorted((root / "tests/system").rglob("*.c")):
        if "UNITY_BEGIN()" in path.read_text(encoding="utf-8"):
            found.add(path.parent.name if path.name == "main.c" else path.stem)

    return found


def find_conditions(root):
    """A text for each case that is only there on some systems, because nobody would see that it is missing"""
    for path in sorted((root / "tests/system").rglob("*.c")):
        conditions = []

        for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
            if directive := re.match(r"\s*#\s*(if|endif)", line):
                conditions = conditions + \
                    [line.strip()] if directive[1] == "if" else conditions[:-1]
            elif conditions and re.search(r"\bRUN_TEST\s*\(", line):
                yield f"{path.relative_to(root)}:{number}: this test does not run everywhere, because of " \
                    f"'{conditions[-1]}'. Use SKIPPED_TEST() with the reason."


def find_linux(root, place):
    """What "make run-systests" runs in this directory, without the comments"""
    text = (root / "tests/system" /
            DIRECTORIES[place] / "CMakeLists.txt").read_text(encoding="utf-8")
    text = re.sub(r"#.*", "", text)
    target = re.search(
        r"add_custom_target\(run-systests\b(.*?)\n\)", text, re.DOTALL)

    return set(re.findall(r"\btest_(\w+)\.testpass", target[1])) if target else set()


def read_workflow(root, name):
    """The workflow without its comments"""
    text = (root / ".github/workflows" / name).read_text(encoding="utf-8")

    return re.sub(r"(^|\s)#.*", "", text)


def split_clients(names, place):
    """client_NAME is the suite NAME with the client, and the command line always uses it"""
    clients = {name.removeprefix("client_")
               for name in names if name.startswith("client_")}
    clients |= {"cli" for name in names if name in ("cli", "cli-remote")}
    others = {name for name in names if not name.startswith(
        ("client_", "cli"))}

    return {place: others, f"{place}-client": clients}


def find_nuttx(root):
    """Where the suites run, in the simulator and in QEMU. Each of the two has to run all of them."""
    places = {"sim": set(), "qemu": set()}
    text = read_workflow(root, WORKFLOWS["nuttx"])

    for board, suites in re.findall(r"- board: (\S+)\s+suites: (.+)", text):
        places["sim" if board == "sim" else "qemu"] |= set(suites.split())

    return places


def find_zephyr(root):
    """The same for Zephyr. There, each board has the same suites."""
    text = read_workflow(root, WORKFLOWS["zephyr"])
    suites = re.search(r"^ +suites:\n((?: +- .+\n)+)", text, re.MULTILINE)
    names = set(re.findall(r"[\w-]+", re.sub(r"^ +- ", "",
                suites[1], flags=re.MULTILINE))) if suites else set()

    if "cli/build.sh" in text and "cli/test_cli.py" in text:
        names.add("cli")

    boards = re.findall(r"^ +board:\n((?: +- .+\n)+)", text, re.MULTILINE)
    complete = boards and all(
        "native_sim" in part and "mps2" in part for part in boards)

    return {"sim": names, "qemu": names if complete else set()}


def find_hidden(root):
    """A text for each place in a workflow that could hide a suite"""
    for name in WORKFLOWS.values():
        for found in HIDDEN.findall(read_workflow(root, name)):
            yield f"{name}: '{found}' could hide a suite. Remove the line instead, and add the reason to suites.py."


def find_runs(root):
    """For each place and each kind of computer, the suites that run there"""
    runs = {(place, ""): find_linux(root, place) for place in LINUX}

    for system, places in (("nuttx", find_nuttx(root)), ("zephyr", find_zephyr(root))):
        for kind, names in places.items():
            for place, suites in split_clients(names, system).items():
                runs[place, kind] = suites

    return runs


def check(root, skips=SKIPS):
    """Returns a text for each mistake"""
    runs = find_runs(root)
    suites = find_suites(root)
    started = set().union(*runs.values())
    skipped = {}
    errors = [*find_hidden(root), *find_conditions(root)]

    for name, places, reason in skips:
        if not reason.strip():
            errors.append(f"suites.py: '{name}' needs a reason")
        if name not in suites | started:
            errors.append(f"suites.py: there is no suite '{name}'")
        for place in places:
            if (name, place) in skipped:
                errors.append(
                    f"suites.py: '{name}' is there twice for {place}")
            skipped[name, place] = reason

    for (place, kind), names in runs.items():
        where = f"{place} ({kind})" if kind else place

        # The form of the file is a more probable reason than that somebody has removed everything
        if not names and not runs.get((f"{place}-client", kind)) and not runs.get((place.removesuffix("-client"), kind)):
            if not place.endswith("-client"):
                file = WORKFLOWS.get(
                    place, f"tests/system/{DIRECTORIES.get(place)}/CMakeLists.txt")
                errors.append(f"There is no suite at all on {where}. Maybe suites.py does not understand the form of {file} "
                              "anymore.")
            continue

        for name in sorted(suites | started):
            if name in names and (name, place) in skipped:
                errors.append(
                    f"'{name}' runs on {where}, so remove it from suites.py")
            elif name not in names and (name, place) not in skipped:
                errors.append(f"CI does not run '{name}' on {where}. "
                              "If this is right, add the reason to suites.py.")

    return errors


def list_suites(root, place, skips=SKIPS):
    """The names for a script: first the ones with the library, and then the ones with the client"""
    skipped = {(name, skipped_place)
               for name, places, _ in skips for skipped_place in places}
    suites = sorted(find_suites(root))

    return [name for name in suites if (name, place) not in skipped] + [
        f"client_{name}" for name in suites if (name, f"{place}-client") not in skipped]


def main(arguments):
    """Returns the exit status"""
    if arguments == ["check"]:
        errors = check(ROOT)
        print("\n".join(errors) or "Each suite runs everywhere, or has a reason",
              file=sys.stderr if errors else sys.stdout)
        return 1 if errors else 0

    if len(arguments) == 2 and arguments[0] == "list" and arguments[1] in ("nuttx", "zephyr"):
        print(" ".join(list_suites(ROOT, arguments[1])))
        return 0

    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
