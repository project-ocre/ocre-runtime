#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Check that the licenses of all the files of an SBOM are accepted.

The accepted ones are in licenses.conf. Check docs/contributing/Sbom.md.
"""

import argparse
import collections
import json
import pathlib
import sys

from licenses import CONFIGURATION, LicenseError, Licenses


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--licenses", type=pathlib.Path,
                        default=CONFIGURATION, help="instead of licenses.conf")
    parser.add_argument("documents", type=pathlib.Path,
                        nargs="+", metavar="document")
    args = parser.parse_args()

    files = set()
    failures = []
    try:
        licenses = Licenses(args.licenses)
        for path in args.documents:
            document = json.loads(path.read_text(encoding="utf-8"))
            if not document.get("files"):
                raise LicenseError(f"There are no files in {path}")
            files.update((file["fileName"][2:], file["licenseConcluded"])
                         for file in document["files"])
    except (LicenseError, OSError, ValueError) as error:
        sys.exit(f"{parser.prog}: {error}")

    for name, license in sorted(files):
        try:
            if license == "NOASSERTION":
                failures.append(f"{name}: the license is not known")
            elif not licenses.accepts(license, name):
                failures.append(f"{name}: '{license}' is not accepted")
        except LicenseError as error:
            failures.append(f"{name}: {error}")

    count = collections.Counter(license for _, license in files)
    for license, number in sorted(count.items()):
        print(f"{number:6} files: {license}")
    if failures:
        print("\n".join(failures))
        sys.exit(
            "The licenses are not all accepted. Check docs/contributing/Sbom.md.")


if __name__ == "__main__":
    main()
