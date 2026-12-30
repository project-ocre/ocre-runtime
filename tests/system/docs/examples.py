#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""The examples in the pages about virtual files, to test that they work as they are there.

A comment in the page, which readers do not see, says what the next block is:

<!-- file: NAME -->      This file, or the next part of it
<!-- run: TARGET... -->  Commands. The block after them is their output
<!-- output: NAME -->    The output of the program that is built from NAME.c
<!-- not run: REASON --> Nothing

The commands that compile a program for a container are found without it. If
there is another program or "ocre run" without such a comment, it is an error.
So nobody can forget to test a new example. It is also an error if a page has a
link to another one that is not there, or if no page has a link to it.
"""

import argparse
import os
import pathlib
import re
import subprocess
import sys

DOCS = pathlib.Path(__file__).resolve().parents[3] / "docs"
INDEX = DOCS / "using/vfs/README.md"

# The pages about virtual files. The ones for users are together. Each other one is in the group of its readers.
PAGES = {
    *INDEX.parent.rglob("*.md"),
    DOCS / "containers/FromOcreApi.md",
    DOCS / "building/application/VirtualFiles.md",
    DOCS / "building/application/WritingDrivers.md",
    DOCS / "how-it-works/VirtualFiles.md",
}

# This image does not exist. It is for the lines that only explain an option.
ANY_IMAGE = "my-image"

COMPILER = "/opt/wasi-sdk/bin/clang "

# The pages call ocre-image without its path
TOOLS = DOCS.parent / "ocre-sdk/tools"


class Run:
    def __init__(self, page, targets, commands):
        self.page = page
        self.targets = targets
        self.commands = commands
        self.output = None


class Examples:
    def __init__(self):
        self.files = {}
        self.builds = []
        self.runs = []
        self.outputs = {}
        self.links = {INDEX}
        for path in sorted(PAGES):
            self.read(path)
        if PAGES != self.links:
            raise ValueError("Pages that are missing, or without a link: "
                             f"{sorted(map(str, PAGES ^ self.links))}")
        for run in self.runs:
            if run.output is None:
                raise ValueError(f"{run.page}: no output for {run.commands}")

    def read(self, path):
        text = path.read_text(encoding="utf-8")
        for link in re.findall(r"\]\(([\w./-]+\.md)[#)]", text):
            other = (path.parent / link).resolve()
            if other != path and (other in PAGES or INDEX.parent in other.parents):
                self.links.add(other)
        files = {}
        last_run = None
        kind = value = ""
        # A comment, or a block with its indentation, its language and its content
        for match in re.finditer(r"^<!-- (file|run|output|not run): (.*?) -->$|^( *)```(\w*)\n(.*?)^\3```$",
                                 text, re.MULTILINE | re.DOTALL):
            if match[1]:
                kind, value = match[1], match[2]
                continue
            language = match[4]
            block = re.sub(f"^{match[3]}", "", match[5], flags=re.MULTILINE)
            run, last_run = last_run, None
            if kind == "file":
                previous = files.get(value)
                files[value] = f"{previous}\n{block}" if previous else block
            elif kind == "run":
                last_run = Run(str(path.relative_to(DOCS)), value.split(", "),
                               block.splitlines())
                self.runs.append(last_run)
            elif kind == "output":
                self.outputs[value] = block
            elif kind == "not run":
                pass
            elif run and not language:
                run.output = block
            elif language == "sh" and block.startswith((COMPILER, "ocre-image build ")):
                self.builds += block.splitlines()
            elif " main(" in block or ("ocre run " in block and ANY_IMAGE not in block):
                raise ValueError(
                    f"{path}: this example is not tested. Check {__file__}:\n{block}")
            kind = ""
        for name in files:
            if name in self.files:
                raise ValueError(f"{path}: there is already a file {name}")
        self.files.update(files)

    def build(self, directory):
        """Write all the files, and compile the ones for the containers with the commands of the pages"""
        os.makedirs(directory, exist_ok=True)
        for name, text in self.files.items():
            path = pathlib.Path(directory, name)
            # If it is the same, do not build again what depends on it
            if not path.exists() or path.read_text(encoding="utf-8") != text:
                path.write_text(text, encoding="utf-8")
        environment = {**os.environ,
                       "PATH": f"{TOOLS}{os.pathsep}{os.environ['PATH']}"}
        for command in self.builds:
            # Without the digest that ocre-image prints
            subprocess.run(command, shell=True, check=True, cwd=directory, env=environment,
                           stdout=subprocess.DEVNULL)

    def check(self, name, program):
        """Run a program of the host, and compare its output. Returns if it is right."""
        result = subprocess.run(
            [program], stdout=subprocess.PIPE, text=True, check=False)
        if result.returncode == 0 and result.stdout == self.outputs[name]:
            return True
        print(f"It ended with {result.returncode}, and wrote:\n{result.stdout}\n"
              f"but this was expected:\n{self.outputs[name]}")
        return False


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    build = commands.add_parser(
        "build", help="write all the files, and build the images")
    build.add_argument("directory")
    check = commands.add_parser(
        "check", help="run programs, and compare what they write with the pages")
    check.add_argument("programs", nargs="+", metavar="NAME=PROGRAM")
    args = parser.parse_args()

    examples = Examples()
    if args.command == "build":
        examples.build(args.directory)
        return

    failures = 0
    for line, argument in enumerate(args.programs, 1):
        name, program = argument.split("=", 1)
        success = examples.check(name, program)
        failures += not success
        # The same as the other tests, which use Unity
        result = "PASS" if success else "FAIL: Wrong output"
        print(f"{__file__}:{line}:{name}:{result}")
    print("\n-----------------------")
    print(f"{len(args.programs)} Tests {failures} Failures 0 Ignored")
    print("FAIL" if failures else "OK")
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
