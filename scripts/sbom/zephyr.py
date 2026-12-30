#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Write the SBOM of a firmware, in the format SPDX 2.3 (JSON).

It takes the source files, and where they come from, from "west spdx", and the
headers from ninja. "west spdx" does not know the parts of Ocre, the licenses
in licenses.conf, and the libraries of the compiler, and some of what it writes
is not valid. So this puts everything together in one document.

The build needs -DCONFIG_BUILD_OUTPUT_META=y. Check docs/contributing/Sbom.md.
"""

import argparse
import collections
import os
import pathlib
import re
import sys

from licenses import CONFIGURATION, LicenseError
from spdx import ROOT, Component, Sbom, SbomError, find_static_libraries, run, write

# The tags of "west spdx" for a component, and their names in JSON
PACKAGE_TAGS = {
    "PackageDownloadLocation": "downloadLocation",
    "PackageVersion": "versionInfo",
    "PackageSupplier": "supplier",
}

# The files with the firmware and the images. Each board has at most one of them.
MERGED = ("merged.hex", "merged.bin")

File = collections.namedtuple("File", "module name license")


class WestDocuments:
    """What "west spdx" wrote"""

    def __init__(self, directory):
        self.packages = {}
        self.files = {}
        self.related = collections.defaultdict(set)
        for name in ("app", "zephyr", "build"):
            self._read(
                (directory / f"{name}.spdx").read_text(encoding="utf-8"))

    def _read(self, text):
        # Nothing in these texts is a tag
        text = re.sub(r"<text>.*?</text>", "", text, flags=re.DOTALL)
        module = package = name = identifier = None
        for line in text.splitlines():
            tag, _, value = line.partition(": ")
            if tag == "PackageName":
                match = re.fullmatch("(.*)-sources", value)
                module = match and match[1]
                package = self.packages.setdefault(module, {})
            elif tag in PACKAGE_TAGS:
                package[PACKAGE_TAGS[tag]] = value
            elif tag == "ExternalRef":
                category, kind, locator = value.split(" ", 2)
                package.setdefault("externalRefs", []).append(
                    {"referenceCategory": category, "referenceType": kind, "referenceLocator": locator})
            elif tag == "FileName":
                name = value
            elif tag == "SPDXID":
                identifier = value
            elif tag == "LicenseConcluded":
                # It can be between parentheses
                license = re.sub(r"^\(([^()]*)\)$", r"\1", value)
                self.files[identifier] = File(
                    module, name, None if license == "NOASSERTION" else license)
            elif tag == "Relationship":
                element, kind, related = value.split(" ")
                if kind in ("GENERATED_FROM", "STATIC_LINK"):
                    self.related[element].add(related.rpartition(":")[2])

    def find_sources(self, name):
        """All the files that this one was made from, and that were not made from others"""
        pending = [key for key, file in self.files.items()
                   if file.name == name]
        if not pending:
            raise SbomError(f"west spdx does not know {name}")
        found = set()
        while pending:
            identifier = pending.pop()
            if identifier not in found and identifier in self.files:
                found.add(identifier)
                pending += self.related[identifier]
        return [self.files[identifier] for identifier in found if not self.related[identifier]]


class ZephyrSbom(Sbom):
    def __init__(self, source, build, configuration):
        directory = build / "spdx"
        run("west", "spdx", "-d", build, "-s", directory, directory=source)
        self.documents = WestDocuments(directory)
        super().__init__(source, build, configuration)
        self.board = self.cache["BOARD"].replace("/", "_")

    def _find_components(self):
        """The ones of licenses.conf for Ocre, and the modules of Zephyr"""
        self.zephyr = pathlib.Path(self.cache["ZEPHYR_BASE"]).resolve()
        # The paths of the files in "west spdx" start here
        self.directories = {
            "zephyr": self.zephyr.parent,
            "app": pathlib.Path(self.cache["CMAKE_HOME_DIRECTORY"]),
            None: self.build,
        }
        components = super()._find_components()
        for name, path in re.findall(r'^"(.*?)":"(.*?)":', (self.build / "zephyr_modules.txt").read_text(),
                                     re.MULTILINE):
            self.directories[name] = pathlib.Path(path).resolve()
        for name, package in self.documents.packages.items():
            path = self.directories.get(name)
            if name == "zephyr":
                path = self.zephyr
            # Ocre is also a module
            if name not in (None, "app") and path != self.source:
                package = {"licenseDeclared": "NOASSERTION", **package}
                components.append(Component(name, path, name, package))
        return components

    def add_firmware(self):
        compiled = self._read_dependencies()
        files = {}
        for file in self.documents.find_sources("./zephyr/zephyr.elf"):
            path = (self.directories[file.module] / file.name).resolve()
            license = file.license
            # For "west spdx", the objects of an object library of CMake are the sources of the library that has them.
            # But there, it does not tell where they come from.
            if self.build in path.parents and path.suffix in (".o", ".obj"):
                if path not in compiled:
                    raise SbomError(
                        f"{path} is in the firmware, but neither west spdx nor ninja know its source file")
                path = compiled[path][0]
                license = None
            files[path] = files.get(path) or license
        for path in self._find_headers(files, compiled.values()):
            files.setdefault(path, None)
        # The images are only in these files, together with the firmware
        if any((self.build / "zephyr" / name).exists() for name in MERGED):
            files.update((path, None) for path in self.build.glob(
                "modules/*/ocre-core/var/lib/ocre/images/**/*") if path.is_file())
        # Some modules only have libraries for a part of the hardware, without the source code
        libraries = []
        for path in find_static_libraries(self.build / "zephyr/zephyr.map", self.build):
            if self.find_component(path):
                files.setdefault(path, None)
            else:
                libraries.append(path)
        self.add_program(self.build / "zephyr/zephyr.elf", files, libraries)

    def _read_dependencies(self):
        """The files that each object was made from, with the source file first"""
        result = {}
        for part in run("ninja", "-C", self.build, "-t", "deps").split("\n\n"):
            lines = part.splitlines()
            paths = [pathlib.Path(os.path.realpath(self.build / line.strip())) for line in lines
                     if line.startswith("    ")]
            if paths:
                name = lines[0].partition(": #deps")[0]
                result[(self.build / name).resolve()] = paths
        return result

    def _find_headers(self, sources, compiled):
        compiler = pathlib.Path(self.cache["CMAKE_C_COMPILER"]).resolve()
        toolchain = [compiler.parents[1]]
        sdk = self.cache.get("ZEPHYR_SDK_INSTALL_DIR")
        if sdk:
            toolchain.append(pathlib.Path(sdk).resolve())
        headers = set()
        for source, *others in compiled:
            if source in sources:
                headers.update(others)
        return {path for path in headers
                if self.find_component(path) or not any(directory in path.parents for directory in toolchain)}


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--build", type=pathlib.Path,
                        required=True, help="build directory, of west")
    parser.add_argument("--source", type=pathlib.Path,
                        default=ROOT, help="the source code of Ocre")
    parser.add_argument("--licenses", type=pathlib.Path,
                        default=CONFIGURATION, help="instead of licenses.conf")
    parser.add_argument("--name",
                        help="name of the firmware. The default is ocre-firmware- and the board")
    parser.add_argument("--package", type=pathlib.Path,
                        help="the file with the firmware, to add its checksum. The default is zephyr.uf2, merged.hex or merged.bin")
    parser.add_argument("--output", type=pathlib.Path, required=True)
    args = parser.parse_args()

    try:
        sbom = ZephyrSbom(args.source.resolve(),
                          args.build.resolve(), args.licenses)
        sbom.add_firmware()
        files = [args.package] if args.package else [
            path for path in (sbom.build / "zephyr" / name for name in ("zephyr.uf2", *MERGED)) if path.exists()]
        name = args.name or f"ocre-firmware-{sbom.board}"
        write(sbom.create(name, files[0] if files else None), args.output)
    except (SbomError, LicenseError, OSError) as error:
        sys.exit(f"{parser.prog}: {error}")


if __name__ == "__main__":
    main()
