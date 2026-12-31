#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Write the SBOM of programs for Linux, in the format SPDX 2.3 (JSON).

It has the source files that are really in the programs. The debug information
of a program has the names of the files that were compiled for it, and the
compiler knows which headers they include. So the build needs -DOCRE_SBOM=ON.
Check docs/contributing/Sbom.md.
"""

import argparse
import collections
import concurrent.futures
import json
import os
import pathlib
import re
import shlex
import sys

from licenses import CONFIGURATION, LicenseError
from spdx import ROOT, Sbom, SbomError, find_static_libraries, run, write

# The headers of the C library, the compiler and the shared libraries. They are not our content.
SYSTEM_DIRECTORIES = (pathlib.Path("/usr"), pathlib.Path("/lib"))


def is_from_system(path):
    return any(directory in path.parents for directory in SYSTEM_DIRECTORIES)


def find_units(program):
    """The source files that were compiled for this program, from its debug information"""
    units = set()
    name = None
    for line in run("readelf", "-W", "--debug-dump=info", "--dwarf-depth=1", program).splitlines():
        if "(DW_TAG_" in line:
            name = None
        match = re.match(
            r"\s*<\w+>\s+DW_AT_(name|comp_dir)\s*:\s*(?:\([^)]*\)(?: \([^)]*\))?:\s*)?(.*?)\s*$", line)
        if not match:
            continue
        # The name is before the directory
        if match[1] == "name":
            name = match[2]
        elif name:
            units.add(pathlib.Path(os.path.realpath(
                os.path.join(match[2], name))))
    if not units:
        raise SbomError(
            f"{program} has no debug information. Use -DOCRE_SBOM=ON for its build.")
    return units


def find_shared_libraries(program):
    return re.findall(r"\(NEEDED\).*\[(.*)\]", run("readelf", "-W", "-d", program))


class Commands:
    """The commands of the build, from compile_commands.json"""

    def __init__(self, build):
        self.files = collections.defaultdict(list)
        objects = []
        for entry in json.loads((build / "compile_commands.json").read_text()):
            command = entry.get("arguments") or shlex.split(entry["command"])
            directory = entry["directory"]
            compiled = pathlib.Path(
                directory, command[command.index("-o") + 1])
            # The others were not built, so they are not in the programs
            if compiled.exists():
                objects.append(compiled)
                path = pathlib.Path(os.path.realpath(
                    os.path.join(directory, entry["file"])))
                self.files[path].append((directory, command))
        self._check_debug_information(objects)

    @staticmethod
    def _check_debug_information(objects):
        """Without it, a file would be missing in the SBOM, and nobody would notice"""
        if not objects:
            raise SbomError("Nothing was built")
        # With only one file, readelf does not print its name
        for part in run("readelf", "-W", "-S", *objects, objects[0]).split("\nFile: ")[1:]:
            sizes = re.findall(
                r"\] \.(?:text|data|rodata|bss)\S*\s+\w+\s+\w+\s+\w+\s+(\w+)", part)
            # Some files are empty with this configuration
            if ".debug_line" not in part and any(int(size, 16) for size in sizes):
                raise SbomError(
                    f"{part.splitlines()[0]} has no debug information. Use -DOCRE_SBOM=ON.")

    def find_headers(self, unit):
        """All the files that the compiler reads for this one"""
        files = {unit}
        # The compiler does not read other files for them
        if unit.suffix == ".s":
            return files
        for directory, command in self.files[unit]:
            arguments = []
            skip = False
            for argument in command:
                if skip:
                    skip = False
                elif argument in ("-o", "-MF", "-MT", "-MQ"):
                    skip = True
                elif argument not in ("-c", "-MD", "-MMD"):
                    arguments.append(argument)
            output = run(*arguments, "-M",
                         directory=directory).replace("\\\n", " ")
            names = re.split(r"(?<!\\)\s+", output.partition(": ")[2].strip())
            files.update(pathlib.Path(os.path.realpath(os.path.join(directory, name.replace("\\ ", " "))))
                         for name in names)
        return files


def add_program(sbom, commands, program):
    # What comes from a static library of the system can have debug information too. Its library is in the map of the linker.
    units = {unit for unit in find_units(program)
             if unit in commands.files or not is_from_system(unit)}
    unknown = [str(unit) for unit in units if unit not in commands.files]
    if unknown:
        unknown = ", ".join(sorted(unknown))
        raise SbomError(
            f"{program} has files that this build did not compile: {unknown}")
    with concurrent.futures.ThreadPoolExecutor() as executor:
        files = set().union(*executor.map(commands.find_headers, units))
    files = {path: None for path in files
             if sbom.find_component(path) or not is_from_system(path)}
    static_libraries = find_static_libraries(
        program.with_name(f"{program.name}.map"), sbom.build, (program.resolve().parent, sbom.build))
    package = sbom.add_program(
        program, files, static_libraries, find_shared_libraries(program))
    # It is also in the program without the debug information
    build_id = re.search(r"Build ID: (\w+)",
                         run("readelf", "-W", "-n", program))
    if build_id:
        package["comment"] = f"Build ID: {build_id[1]}"


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--build", type=pathlib.Path,
                        required=True, help="build directory, of CMake")
    parser.add_argument("--source", type=pathlib.Path,
                        default=ROOT, help="the source code of Ocre")
    parser.add_argument("--licenses", type=pathlib.Path,
                        default=CONFIGURATION, help="instead of licenses.conf")
    parser.add_argument("--name", required=True,
                        help="name of what has the programs, such as ocre-server")
    parser.add_argument("--package", type=pathlib.Path,
                        help="the package with the programs, to add its checksum")
    parser.add_argument("--output", type=pathlib.Path, required=True)
    parser.add_argument("programs", type=pathlib.Path,
                        nargs="+", metavar="program")
    args = parser.parse_args()

    try:
        sbom = Sbom(args.source, args.build, args.licenses)
        commands = Commands(sbom.build)
        for program in args.programs:
            add_program(sbom, commands, program)
        write(sbom.create(args.name, args.package), args.output)
    except (SbomError, LicenseError, OSError) as error:
        sys.exit(f"{parser.prog}: {error}")


if __name__ == "__main__":
    main()
