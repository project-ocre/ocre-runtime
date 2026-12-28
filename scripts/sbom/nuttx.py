#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Write the SBOM of a firmware for NuttX, in the format SPDX 2.3 (JSON).

The map of the linker tells which objects are really in the firmware. The files
Make.dep, which NuttX creates, have their source files and the headers. It does
not use the debug information, because the code for the ESP32-S3 is larger with
it.

The build is the one of src/samples/firmware/nuttx/build.sh. Check
docs/contributing/Sbom.md.
"""

import argparse
import collections
import functools
import os
import pathlib
import re
import sys

from licenses import CONFIGURATION, LicenseError
from spdx import ROOT, Component, Sbom, SbomError, find_libraries, run, write

# The headers of the C library and the compiler. They are not our content.
TOOLCHAIN_DIRECTORIES = (pathlib.Path("/usr"), pathlib.Path("/opt"))


def real_path(directory, name):
    return pathlib.Path(os.path.realpath(os.path.join(directory, name)))


class NuttxSbom(Sbom):
    def _read_cache(self):
        """There is no CMake, but the options of NuttX are similar"""
        text = (self.build / "nuttx/.config").read_text()
        return dict(re.findall(r"^CONFIG_(\w+)=(.*)$", text, re.MULTILINE))

    def _find_components(self):
        components = super()._find_components()
        for name, values in self.licenses.components.items():
            path = self.build / values.get("nuttx", "")
            if "nuttx" in values and path.exists():
                option = values.get("version_option")
                if option:
                    # Without it, the files can still be there from an older build, but not in the firmware
                    values = {**values,
                              "version": self.cache.get(option, "").strip('"')}
                components.append(
                    Component(name, path, name, self._describe(name, path, values)))
        return components

    def _read_dependencies(self):
        """For each directory with a Make.dep and each object there, its source files, and everything that they read"""
        result = collections.defaultdict(lambda: collections.defaultdict(list))
        for path in self.build.glob("*/**/Make.dep"):
            # Some libraries have another directory for their objects
            directory = path.parent
            if directory.name == "bin":
                directory = directory.parent
            text = path.read_text(
                encoding="utf-8", errors="replace").replace("\\\n", " ")
            for target, names in re.findall(r"^([^#\s][^:\n]*):[ \t]+(\S.*)$", text, re.MULTILINE):
                files = [real_path(directory, name)
                         for name in re.split(r"(?<!\\)\s+", names.strip())]
                result[directory][pathlib.Path(target).name].append(files)
        return result

    def _find_objects(self, program):
        """The archive and the name of each object that has something in the memory of the board"""
        sections = [
            (int(address, 16), int(address, 16) + int(size, 16)) for address, size in re.findall(
                r"^\s*\[ *\d+\] \S+ +\S+ +(\w+) \w+ (\w+) \w+ +\w*A", run("readelf", "-SW", program), re.MULTILINE)]
        text = program.with_name("nuttx.map").read_text(
            encoding="utf-8", errors="replace")
        result = set()
        for address, size, path, member in re.findall(
                r"[ \t](0x\w+)[ \t]+(0x\w+)[ \t]+(\S[^()\n]*\.[ao])(?:\(([^()\n]+)\))?$",
                text.partition("\nLinker script and memory map\n")[2], re.MULTILINE):
            if int(size, 16) and any(start <= int(address, 16) < end for start, end in sections):
                result.add((path, member))
        return result

    @functools.lru_cache(maxsize=None)
    def _find_directories(self, archive):
        """Where the objects of an archive of NuttX were compiled"""
        if archive == "libapps.a":
            return [self.build / "apps"]
        return [path.parent for path in (self.build / "nuttx").glob(f"*/**/{archive}") if path.parent.name != "staging"]

    def _find_files(self, dependencies, directories, name):
        """The source files of an object, with everything that they read"""
        # The applications of NuttX add a number to the name in the archive
        name_without_number = re.sub(r"_\d+\.o$", ".o", name)
        found = [files for directory, targets in dependencies.items()
                 if any(root == directory or root in directory.parents for root in directories)
                 for files in targets.get(name) or targets.get(name_without_number, [])]
        if not found and ".s." in name:
            # The compiler does not read other files for them, so NuttX does not write them to Make.dep
            source = name.partition(".s.")[0] + ".s"
            found = [[path] for path in {
                real_path("/", path) for path in (self.build / "apps").rglob(source)}]
        if not found:
            raise SbomError(
                f"{name} is in the firmware, but no Make.dep has it")
        return found

    def add_firmware(self):
        program = self.build / "nuttx/nuttx"
        staging = self.build / "nuttx/staging"
        dependencies = self._read_dependencies()
        objects = self._find_objects(program)
        if not objects:
            raise SbomError(f"The map of {program} has no objects")
        files = set()
        for path, member in objects:
            relative = not os.path.isabs(path)
            path = real_path("/", path)
            if relative:
                # The linker runs there, and gets the first objects without an archive
                directories = self._find_directories("libarch.a")
            elif path.parent == staging:
                directories = self._find_directories(path.name)
            else:
                continue
            for found in self._find_files(dependencies, directories, member or path.name):
                files.update(found)
        # The others are from the C library and the compiler
        files = {path for path in files
                 if self.find_component(path) or not any(directory in path.parents for directory in TOOLCHAIN_DIRECTORIES)}
        files.update(self._find_binary_files())
        libraries = []
        for path in find_libraries(program.with_name("nuttx.map")):
            if self.build not in path.parents:
                libraries.append(path)
            elif staging not in path.parents:
                # Without source code, for example for Wi-Fi
                files.add(path)
        self.add_program(
            program, dict.fromkeys(files), sorted(libraries))

    def _find_binary_files(self):
        """The files that the assembler puts into the firmware as they are"""
        if "CYW43439_FIRMWARE_BIN_PATH" in self.cache:
            yield from (self.build / "cyw43-driver/firmware").glob("w43439A0_*.h")


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--build", type=pathlib.Path,
                        required=True, help="build directory, of build.sh")
    parser.add_argument("--source", type=pathlib.Path,
                        default=ROOT, help="the source code of Ocre")
    parser.add_argument("--licenses", type=pathlib.Path,
                        default=CONFIGURATION, help="instead of licenses.conf")
    parser.add_argument("--name", required=True,
                        help="name of the firmware, such as ocre-nuttx-esp32s3-devkit")
    parser.add_argument("--package", type=pathlib.Path,
                        help="the file with the firmware, to add its checksum. The default is nuttx.uf2 or nuttx.bin")
    parser.add_argument("--output", type=pathlib.Path, required=True)
    args = parser.parse_args()

    try:
        sbom = NuttxSbom(args.source, args.build, args.licenses)
        sbom.add_firmware()
        files = [args.package] if args.package else [
            path for path in (sbom.build / "firmware" / name for name in ("nuttx.uf2", "nuttx.bin")) if path.exists()]
        write(sbom.create(args.name, files[0] if files else None), args.output)
    except (SbomError, LicenseError, OSError) as error:
        sys.exit(f"{parser.prog}: {error}")


if __name__ == "__main__":
    main()
