#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Write all the license texts and copyrights that have to be given to others
together with a firmware.

It only needs the SBOM of the firmware. It fails if the text of a license is
missing. Check docs/contributing/Sbom.md.
"""

import argparse
import collections
import json
import pathlib
import re
import sys

from licenses import CONFIGURATION, TEXTS, LicenseError, Licenses, split

# Their texts want that the copyright of the files is there too
NEED_COPYRIGHT = {"BSD-1-Clause", "BSD-2-Clause",
                  "BSD-3-Clause", "ISC", "MIT"}

LINE = "=" * 100


class Notices:
    def __init__(self, document, licenses):
        self.extracted = {license["licenseId"]: license["extractedText"]
                          for license in document.get("hasExtractedLicensingInfos", ())}
        # For each license, the copyrights of each project
        self.licenses = collections.defaultdict(
            lambda: collections.defaultdict(list))
        self.attributions = {}

        files = {file["SPDXID"]: file for file in document["files"]}
        for package in document["packages"]:
            name = package["name"]
            if package.get("attributionTexts"):
                self.attributions[name] = "\n\n".join(
                    package["attributionTexts"])
            for identifier in package.get("hasFiles", ()):
                self._add_file(name, files[identifier], licenses)

        # The shared libraries are not in what we give to others
        static = {relationship["relatedSpdxElement"] for relationship in document["relationships"]
                  if relationship["relationshipType"] == "STATIC_LINK"}
        for package in document["packages"]:
            if package["SPDXID"] in static and "hasFiles" not in package:
                for license in split(package["licenseConcluded"]):
                    # Only to have the name there
                    self.licenses[license][package["name"]] += []

    def _add_file(self, project, file, licenses):
        name = file["fileName"][2:]
        chosen = licenses.choose(file["licenseConcluded"], name)
        if chosen is None:
            raise LicenseError(
                f"{name}: '{file['licenseConcluded']}' is not accepted")
        copyright = file["copyrightText"]
        for license in chosen:
            lines = self.licenses[license][project]
            if copyright != "NOASSERTION":
                lines += [re.sub(r"^SPDX-FileCopyrightText:\s*(?:Copyright\s+)?", "Copyright ", line)
                          for line in copyright.splitlines()]
            elif license in NEED_COPYRIGHT:
                lines.append(f"(There is no copyright in {name})")

    def _find_text(self, license):
        if license in self.extracted:
            return self.extracted[license].strip("\n")
        texts = []
        for name in license.split(" WITH "):
            path = TEXTS / f"{name}.txt"
            if not path.is_file():
                raise LicenseError(f"There is no {path}, for {license}")
            texts.append(path.read_text(encoding="utf-8").strip("\n"))
        return "\n\n".join(texts)

    def write(self, file):
        for license, projects in sorted(self.licenses.items()):
            print(f"\n{LINE}\n{license}\n{LINE}\n", file=file)
            for project, copyrights in sorted(projects.items()):
                print(f"{project}", file=file)
                for copyright in sorted(set(copyrights)):
                    print(f"    {copyright}", file=file)
            print(f"\n{self._find_text(license)}", file=file)
        for project, text in sorted(self.attributions.items()):
            print(f"\n{LINE}\nNOTICE of {project}\n{LINE}\n", file=file)
            print(text, file=file)


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--licenses", type=pathlib.Path,
                        default=CONFIGURATION, help="instead of licenses.conf")
    parser.add_argument("--output", type=pathlib.Path, required=True)
    parser.add_argument("document", type=pathlib.Path, help="the SBOM")
    args = parser.parse_args()

    # Without a complete file, there must be none
    temporary = args.output.with_name(f"{args.output.name}.new")
    try:
        document = json.loads(args.document.read_text(encoding="utf-8"))
        if not document.get("files"):
            raise LicenseError(f"There are no files in {args.document}")
        notices = Notices(document, Licenses(args.licenses))
        with open(temporary, "w", encoding="utf-8") as file:
            print(f"The licenses of {document['name']}, and the copyrights of its source files. For the license of each\n"
                  "file, check the SBOM.", file=file)
            notices.write(file)
        temporary.replace(args.output)
    except (LicenseError, OSError, ValueError) as error:
        temporary.unlink(missing_ok=True)
        sys.exit(f"{parser.prog}: {error}")
    print(f"{args.output}: {len(notices.licenses)} licenses")


if __name__ == "__main__":
    main()
