#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Test the scripts for the SBOM, with a very small program. Check docs/contributing/Sbom.md."""

import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

SCRIPTS = pathlib.Path(__file__).resolve().parents[2] / "scripts" / "sbom"
sys.path.insert(0, str(SCRIPTS))

from licenses import CONFIGURATION, Licenses, find_copyrights  # noqa: E402
from zephyr import WestDocuments  # noqa: E402

LICENSES = """
[accepted]
Apache-2.0 = The license of Ocre
MIT = Permissive
Apache-2.0 WITH LLVM-exception = Permissive

[component ocre]
path = .
license = Apache-2.0
supplier = Project Ocre
url = https://github.com/project-ocre/ocre-runtime

[component other]
path = other
license = MIT
supplier = Somebody
url = https://example.com/other
version = 1.2.3

[library libc.so.6]
name = glibc
license = LGPL-2.1-or-later
reason = Shared

[library ld-linux*]
name = glibc
license = LGPL-2.1-or-later
reason = Shared

[library *crt*.o]
name = start-files
license = GPL-3.0-or-later WITH GCC-exception-3.1
reason = In every program

[library libgcc.a]
name = libgcc
license = GPL-3.0-or-later WITH GCC-exception-3.1
reason = In every program
"""

# The license of the program also has the one of the start files
PROGRAM = "Apache-2.0 AND GPL-3.0-or-later WITH GCC-exception-3.1 AND MIT"

APACHE = "/* SPDX-License-Identifier: Apache-2.0 */\n"
MIT = "// SPDX-License-Identifier: MIT\n// Copyright (c) 2020 Somebody\n"

# The archive has a file that no program uses, with its own header
FILES = {
    "src/common/version.h": APACHE + '#define OCRE_VERSION_STRING "7.8.9"\n',
    "src/main.c": APACHE + '#include "../other/macro.h"\nint used(void);\nint main(void) { return used() + ZERO; }\n',
    "other/macro.h": MIT + "#define ZERO 0\n",
    "other/used.c": MIT + "#include <stdio.h>\nint used(void) { return puts(\"\") < 0; }\n",
    "other/unused.c": MIT + '#include "unused.h"\nint unused(void) { return 1; }\n',
    "other/unused.h": MIT,
    "other/code.s": MIT.replace("//", "#") + ".text\n.global code\ncode: nop\n",
}


def run(*command, directory=None, environment=None):
    return subprocess.run([str(argument) for argument in command], cwd=directory, env=environment, text=True,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT)


class SbomTest(unittest.TestCase):
    maxDiff = None

    def setUp(self):
        directory = tempfile.TemporaryDirectory(prefix="ocre sbom ")
        self.addCleanup(directory.cleanup)
        self.root = pathlib.Path(directory.name).resolve()
        self.source = self.root / "source"
        self.build = self.root / "build"
        self.build.mkdir()
        self.licenses = self.root / "licenses.conf"
        self.licenses.write_text(LICENSES)
        self.files = dict(FILES)
        self.flags = {}
        self.output = self.root / "sbom.spdx.json"

    def compile(self):
        """What CMake does"""
        commands = []
        for name, text in self.files.items():
            path = self.source / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
        for name in self.files:
            if name.endswith(".h"):
                continue
            compiled = name.replace("/", "_") + ".o"
            source = str(self.source / name)
            command = ["cc", *self.flags.get(name, ["-g"]),
                       "-o", compiled, "-c", source]
            self.assertEqual(0, run(*command, directory=self.build).returncode)
            commands.append({"directory": str(self.build),
                             "arguments": command, "file": source})
        (self.build / "compile_commands.json").write_text(json.dumps(commands))
        (self.build / "CMakeCache.txt").write_text("CMAKE_C_COMPILER:FILEPATH=/usr/bin/cc\n")
        libraries = [name.replace("/", "_") + ".o" for name in self.files if name.startswith("other/")
                     and not name.endswith(".h")]
        run("ar", "rcs", "other.a", *libraries, directory=self.build)
        self.link()

    def link(self, *libraries):
        result = run("cc", "-Wl,-u,code", "-Wl,-z,noexecstack", "-Wl,-Map=%.map",
                     "-o", "program", "src_main.c.o", "other.a", *libraries, directory=self.build)
        self.assertEqual(0, result.returncode, result.stdout)

    def create(self, *arguments, message=None):
        result = run(sys.executable, SCRIPTS / "linux.py", "--source", self.source, "--build", self.build,
                     "--licenses", self.licenses, "--name", "ocre-test", "--output", self.output, *arguments,
                     self.build / "program")
        if message:
            self.assertIn(message, result.stdout)
            self.assertNotEqual(0, result.returncode)
            self.assertFalse(self.output.exists())
            return None
        self.assertEqual(0, result.returncode, result.stdout)
        return json.loads(self.output.read_text())

    def check(self, *messages):
        result = run(sys.executable, SCRIPTS / "check.py",
                     "--licenses", self.licenses, self.output)
        for message in messages:
            self.assertIn(message, result.stdout)
        self.assertEqual(bool(messages), result.returncode != 0, result.stdout)
        return result.stdout

    def test_only_what_is_in_the_program(self):
        self.compile()
        document = self.create()
        files = {file["fileName"]: file for file in document["files"]}
        self.assertEqual({"./src/main.c", "./other/macro.h",
                         "./other/used.c", "./other/code.s"}, set(files))
        self.assertEqual("MIT", files["./other/used.c"]["licenseConcluded"])
        self.assertEqual("Copyright (c) 2020 Somebody",
                         files["./other/used.c"]["copyrightText"])

        packages = {package["name"]: package
                    for package in document["packages"]}
        self.assertEqual({"ocre-test", "program", "ocre",
                         "other", "glibc", "start-files"}, set(packages))
        self.assertEqual("7.8.9", packages["ocre-test"]["versionInfo"])
        self.assertEqual(PROGRAM, packages["program"]["licenseConcluded"])
        self.assertEqual("1.2.3", packages["other"]["versionInfo"])
        self.assertEqual({files[name]["SPDXID"] for name in files if name.startswith("./other/")},
                         set(packages["other"]["hasFiles"]))
        relationships = {(relationship["relationshipType"], relationship["relatedSpdxElement"])
                         for relationship in document["relationships"]
                         if relationship["spdxElementId"] == packages["program"]["SPDXID"]}
        self.assertIn(
            ("DYNAMIC_LINK", packages["glibc"]["SPDXID"]), relationships)
        self.assertIn(
            ("STATIC_LINK", packages["other"]["SPDXID"]), relationships)
        self.assertIn(
            ("STATIC_LINK", packages["start-files"]["SPDXID"]), relationships)
        self.assertIn(
            ("GENERATED_FROM", files["./other/used.c"]["SPDXID"]), relationships)
        self.check()

    def test_package(self):
        self.compile()
        package = self.root / "ocre-test_7.8.9.deb"
        package.write_text("package")
        document = self.create("--package", package)
        self.assertEqual("ocre-test_7.8.9.deb",
                         document["packages"][0]["packageFileName"])
        self.assertEqual(run("sha256sum", package).stdout.split()[0],
                         document["packages"][0]["checksums"][0]["checksumValue"])

    def test_no_debug_information(self):
        self.compile()
        run("strip", "program", directory=self.build)
        self.create(message="has no debug information")

        # Only one file, so the program still has the other ones
        for name in ("other/used.c", "other/code.s"):
            self.flags = {name: []}
            self.compile()
            compiled = name.replace("/", "_") + ".o"
            self.create(message=f"{compiled} has no debug information")

    def test_license_not_accepted(self):
        self.files["other/used.c"] = self.files["other/used.c"].replace(
            "MIT", "GPL-2.0-only")
        self.compile()
        document = self.create()
        self.assertEqual(PROGRAM.replace(
            "GPL-3", "GPL-2.0-only AND GPL-3"), document["packages"][0]["licenseConcluded"])
        self.check("other/used.c: 'GPL-2.0-only' is not accepted")

        # Only for this file, and only this license
        for name, license, accepted in (
                ("other/used.c", "GPL-2.0-only", True),
                ("other/code.s", "GPL-2.0-only", False),
                ("other/used.c", "GPL-3.0-only", False),
        ):
            self.licenses.write_text(
                LICENSES + f"[exception {name}]\nlicense = {license}\nreason = A test\n")
            self.check(
                *([] if accepted else ["other/used.c: 'GPL-2.0-only' is not accepted"]))

    def test_expressions(self):
        for license, accepted in (
                ("MIT OR GPL-2.0-only", True),
                ("GPL-2.0-only OR MIT", True),
                ("GPL-2.0-only OR GPL-3.0-only", False),
                ("MIT AND GPL-2.0-only", False),
                ("GPL-2.0-only AND MIT OR Apache-2.0", True),
                ("GPL-2.0-only AND (MIT OR Apache-2.0)", False),
                ("(MIT OR GPL-2.0-only) AND Apache-2.0", True),
                ("Apache-2.0 WITH LLVM-exception", True),
                ("MIT WITH LLVM-exception", False),
        ):
            with self.subTest(license):
                self.files["other/used.c"] = FILES["other/used.c"].replace(
                    "MIT", license)
                self.compile()
                self.create()
                self.check(
                    *([] if accepted else [f"other/used.c: '{license}' is not accepted"]))
        for license in ("MIT AND", "(MIT", "MIT Apache-2.0", "WITH MIT"):
            with self.subTest(license):
                self.files["other/used.c"] = FILES["other/used.c"].replace(
                    "MIT", license)
                self.compile()
                self.create()
                self.check("other/used.c: ", "license expression")

    def test_unknown_license(self):
        self.files["other/macro.h"] = "#define ZERO 0\n"
        self.compile()
        document = self.create()
        self.assertEqual(
            "NOASSERTION", document["packages"][0]["licenseConcluded"])
        self.check("other/macro.h: the license is not known")

        # Somebody read it
        self.licenses.write_text(
            LICENSES + "[file other/macro.h]\nlicense = MIT\nreason = A test\n")
        document = self.create()
        self.assertEqual(PROGRAM, document["packages"][0]["licenseConcluded"])
        self.check()

        # But this has to be accepted too
        self.licenses.write_text(
            LICENSES + "[file other/macro.h]\nlicense = GPL-2.0-only\nreason = A test\n")
        self.create()
        self.check("other/macro.h: 'GPL-2.0-only' is not accepted")

    def test_wrong_license(self):
        """The line in the file is wrong, and somebody has read its text"""
        self.files["other/used.c"] = self.files["other/used.c"].replace(
            "MIT", "MIT-Strange")
        self.compile()
        self.create()
        self.check("other/used.c: 'MIT-Strange' is not accepted")
        for wrong, accepted in (("MIT-Strange", True), ("MIT-Other", False)):
            self.licenses.write_text(
                LICENSES + f"[file other/used.c]\ninstead_of = {wrong}\nlicense = MIT\nreason = A test\n")
            self.create()
            self.check(
                *([] if accepted else ["other/used.c: 'MIT-Strange' is not accepted"]))

    def test_license_that_spdx_does_not_know(self):
        """The document has to have its text"""
        self.files["other/used.c"] = self.files["other/used.c"].replace(
            "MIT", "LicenseRef-Strange")
        exception = "[exception other/used.c]\nlicense = LicenseRef-Strange\nreason = A test\n"
        self.licenses.write_text(LICENSES + exception)
        self.compile()
        self.create(message="There is no text of LicenseRef-Strange")

        self.licenses.write_text(LICENSES + exception + "text = strange.txt\n")
        self.create(message="There is no strange.txt")

        # In the root of the source code, or in a directory above the file
        for directory in (self.source / "other", self.source):
            (directory / "strange.txt").write_text(f"From {directory}\n")
            document = self.create()
            self.assertEqual([{"licenseId": "LicenseRef-Strange", "name": "Strange",
                               "extractedText": f"From {directory}\n"}], document["hasExtractedLicensingInfos"])
            self.check()

    def test_copyrights(self):
        for text, copyrights in (
                ("// Copyright (c) 2020 Somebody */",
                 ["Copyright (c) 2020 Somebody"]),
                (" * Copyright The Project\n * COPYRIGHT 2001 Him",
                 ["Copyright The Project", "COPYRIGHT 2001 Him"]),
                ("# SPDX-FileCopyrightText: 2001 Her\n# SPDX-FileCopyrightText: 2001 Her",
                 ["SPDX-FileCopyrightText: 2001 Her"]),
                ("From NGINX copyright Igor Sysoev\n",
                 ["copyright Igor Sysoev"]),
                # The name can be in the next line
                (" * Copyright (c) 1982, 1986\n *\tThe University.  All rights reserved.\n",
                 ["Copyright (c) 1982, 1986 The University.  All rights reserved."]),
                # And there can be more names
                ("/*\n * Copyright 2007-2022 The OpenSSL Project Authors,\n * Somebody and\n * others\n * Text\n */",
                 ["Copyright 2007-2022 The OpenSSL Project Authors, Somebody and others"]),
                ("/* Copyright (c) 2001 by\n   the Company */\n",
                 ["Copyright (c) 2001 by the Company"]),
                (" * Copyright 2001 Her,\n * Copyright 2002 Him\n",
                 ["Copyright 2001 Her,", "Copyright 2002 Him"]),
                (" * Copyright 2001 Her,\n * COPYRIGHT 2002 Him\n * copyright 2003 It\n",
                 ["Copyright 2001 Her,", "COPYRIGHT 2002 Him", "copyright 2003 It"]),
                ("// Copyright 2001 Rosand\n// Something else",
                 ["Copyright 2001 Rosand"]),
                ("// Copyright 2020\n// SPDX-License-Identifier: MIT",
                 ["Copyright 2020"]),
                ("// Copyright 2020\n\n// Something else", ["Copyright 2020"]),
                # What is behind the comment is not a name
                ("// Copyright 2020 Her,\nint main(void)\n",
                 ["Copyright 2020 Her,"]),
                ("  // Copyright 2020\n  int i;\n", ["Copyright 2020"]),
                ("int i; // Copyright 2020 Her,\nint j;\n",
                 ["Copyright 2020 Her,"]),
                ("# Copyright 2020 Her,\nimport os\n",
                 ["Copyright 2020 Her,"]),
                ("; Copyright 2020 Her,\nmov a, b\n", ["Copyright 2020 Her,"]),
                ("/* Copyright 2020 Her, */\nint main(void)\n",
                 ["Copyright 2020 Her,"]),
                ("  // Copyright 2020 Her,\n  // Him and\n  // others\n  int i;\n",
                 ["Copyright 2020 Her, Him and others"]),
                ("/// Portions Copyright 2020 Her,\n/// Him\n",
                 ["Copyright 2020 Her, Him"]),
                ("#  Copyright 2020 Her,\r\n#  Him\r\nimport os\r\n",
                 ["Copyright 2020 Her, Him"]),
                # In a text, and after an address
                ("Copyright 2020 Her,\nHim\n", ["Copyright 2020 Her, Him"]),
                (" * http://example.com Copyright 2020 Her,\n * Him\n",
                 ["Copyright 2020 Her, Him"]),
                ("the above copyright notice, THE COPYRIGHT HOLDERS, regarding copyright ownership", []),
        ):
            with self.subTest(text):
                self.assertEqual(copyrights, find_copyrights(text))

    def notices(self, *messages):
        """What has to be given to others, or the messages if it fails"""
        output = self.root / "LICENSES.txt"
        output.unlink(missing_ok=True)
        result = run(sys.executable, SCRIPTS / "notices.py",
                     "--licenses", self.licenses, "--output", output, self.output)
        for message in messages:
            self.assertIn(message, result.stdout)
        self.assertEqual(bool(messages), result.returncode != 0, result.stdout)
        self.assertEqual(not messages, output.exists())
        return "" if messages else output.read_text()

    def test_notices(self):
        self.files["other/macro.h"] = "// SPDX-License-Identifier: MIT OR GPL-2.0-only\n#define ZERO 0\n"
        self.files["other/NOTICE.h"] = ""
        self.compile()
        (self.source / "other/NOTICE").write_text("This is from Somebody\n")
        self.create()
        text = self.notices()
        self.assertIn(
            "\nother\n    (There is no copyright in other/macro.h)\n    Copyright (c) 2020 Somebody\n", text)
        self.assertIn("Permission is hereby granted, free of charge", text)
        self.assertIn("Version 2.0, January 2004", text)
        # From the start files, with their exception
        self.assertIn("GNU GENERAL PUBLIC LICENSE\nVersion 3", text)
        self.assertIn("GCC RUNTIME LIBRARY EXCEPTION", text)
        self.assertIn("NOTICE of other\n", text)
        self.assertIn("This is from Somebody\n", text)
        # There is a choice, and glibc is a shared library
        self.assertNotIn("GPL-2.0-only", text)
        self.assertNotIn("LGPL", text)

    def test_notices_without_text(self):
        self.licenses.write_text(LICENSES.replace(
            "MIT = Permissive", "MIT = Permissive\nZlib = Permissive"))
        self.files["other/used.c"] = self.files["other/used.c"].replace(
            "MIT", "Zlib")
        self.compile()
        self.create()
        self.check()
        self.notices("Zlib.txt", "for Zlib")

        # Nobody has accepted this one
        self.licenses.write_text(LICENSES)
        self.notices("other/used.c: 'Zlib' is not accepted")

    def test_reasons(self):
        self.compile()
        self.create()
        for text in ("[file a.c]\nlicense = MIT\n", "[exception a.c]\nlicense = MIT\nreason =\n",
                     "[accepted]\nISC =\n"):
            self.licenses.write_text(
                LICENSES + text if "accepted" not in text else text)
            self.check("there is no reason")

    def test_unknown_component(self):
        header = self.root / "somewhere" / "strange.h"
        header.parent.mkdir()
        header.write_text(MIT)
        self.files["src/main.c"] += f'#include "{header}"\n'
        self.compile()
        self.create(
            message="strange.h is in the program, but it does not belong to any component")

    def test_unknown_download(self):
        """The build has downloaded another project, and nobody has added it"""
        header = self.build / "_deps/strange-src/strange.h"
        header.parent.mkdir(parents=True)
        header.write_text(MIT)
        self.files["src/main.c"] += f'#include "{header}"\n'
        self.compile()
        message = "strange.h is in the program, but it does not belong to any component"
        self.create(message=message)
        with open(self.build / "CMakeCache.txt", "a", encoding="utf-8") as cache:
            cache.write(f"FETCHCONTENT_BASE_DIR:PATH={self.build}/_deps\n")
        self.create(message=message)
        self.licenses.write_text(LICENSES + "[component strange]\nfetched = strange\nlicense = MIT\n"
                                 "supplier = Somebody\nurl = https://example.com/strange\n")
        names = {file["fileName"] for file in self.create()["files"]}
        self.assertIn("./strange/strange.h", names)

        # What the build itself creates is from us
        self.files["src/main.c"] = self.files["src/main.c"].replace(
            str(header), str(self.build / "created.h"))
        (self.build / "created.h").write_text(APACHE)
        self.compile()
        names = {file["fileName"] for file in self.create()["files"]}
        self.assertIn("./build/created.h", names)

    def test_unknown_directory(self):
        """The same for a project that was copied to the repository"""
        self.files["src/strange/include/strange.h"] = MIT
        self.files["src/main.c"] += '#include "strange/include/strange.h"\n'
        self.compile()
        self.create()
        (self.source / "LICENSE").write_text("The one of Ocre")
        self.create()
        self.output.unlink()
        for name in ("LICENSE", "LICENSE.txt", "COPYING"):
            path = self.source / "src/strange" / name
            path.write_text("Another one")
            self.create(
                message="strange.h is in the program, but it does not belong to any component")
            path.unlink()

    def test_purl(self):
        """The tag has to exist in the repository"""
        self.compile()
        for lines, expected in (("", "@1.2.3"), ("tag = v{version}\n", "@v1.2.3"),
                                ("tag = other-{version}\n", "@other-1.2.3"), ("tag =\n", "")):
            with self.subTest(lines):
                self.licenses.write_text(LICENSES.replace(
                    "url = https://example.com/other\n", f"url = https://github.com/Somebody/Other\n{lines}"))
                other, = (package for package in self.create()[
                          "packages"] if package["name"] == "other")
                self.assertEqual("1.2.3", other["versionInfo"])
                self.assertEqual(f"pkg:github/somebody/other{expected}",
                                 other["externalRefs"][0]["referenceLocator"])

    def test_purl_of_ocre(self):
        """Without git, as in the archive with the source code. A release has the tag v7.8.9"""
        pattern = r"\[component ocre\]\n(?:.+\n)+"
        section = re.search(
            pattern, CONFIGURATION.read_text(encoding="utf-8"))[0]
        self.licenses.write_text(
            re.sub(pattern, lambda _: section, LICENSES))
        self.compile()
        ocre, = (package for package in self.create()[
                 "packages"] if package["name"] == "ocre")
        self.assertEqual("7.8.9", ocre["versionInfo"])
        self.assertEqual("pkg:github/project-ocre/ocre-runtime@v7.8.9",
                         ocre["externalRefs"][0]["referenceLocator"])

    def test_unknown_library(self):
        self.compile()
        for name in ("libc.so.6", "*crt*.o"):
            self.licenses.write_text(LICENSES.replace(
                f"[library {name}]", "[library other]"))
            self.create(message="which is not in licenses.conf")

    def test_static_library_of_the_system(self):
        # On Fedora, the one of the C library has debug information, with the names of files that nobody has
        self.compile()
        source = self.root / "system.c"
        source.write_text("int from_system(void) { return 1; }\n")
        for command in (("cc", "-g", f"-fdebug-prefix-map={self.root}=/usr/src/debug/system", "-c", "system.c"),
                        ("ar", "rcs", "libsystem.a", "system.o")):
            result = run(*command, directory=self.root)
            self.assertEqual(0, result.returncode, result.stdout)
        # The map has a table with several spaces between two names
        spaces = self.root / "two  spaces"
        spaces.mkdir()
        shutil.copy(self.root / "libsystem.a", spaces)
        for path in ("../libsystem.a", self.root / "libsystem.a", spaces / "libsystem.a"):
            self.link("-Wl,-u,from_system", path)
            self.assertIn("/usr/src/debug/system",
                          run("readelf", "--debug-dump=info", self.build / "program").stdout)
            self.create(
                message="libsystem.a, which is not in licenses.conf")
        self.licenses.write_text(
            f"{LICENSES}\n[library libsystem.a]\nname = system\nlicense = MIT\nreason = In every program\n")
        document = self.create()
        self.assertEqual({"./src/main.c", "./other/macro.h", "./other/used.c", "./other/code.s"},
                         {file["fileName"] for file in document["files"]})
        names = [package["name"] for package in document["packages"]]
        self.assertIn("system", names)
        self.check()

    def test_no_map(self):
        self.compile()
        (self.build / "program.map").unlink()
        self.create(message="There is no ")

    def test_empty_document(self):
        self.output.write_text('{"files": []}')
        self.check("There are no files")

    def test_west_spdx(self):
        """The files of the firmware, from the three documents. Here, they refer to each other."""
        def file(name, license, identifier):
            return (f"FileName: ./{name}\nSPDXID: SPDXRef-File-{identifier}\nLicenseConcluded: {license}\n"
                    f"FileCopyrightText: <text>\nFileName: ./not-this\n</text>\n")

        def related(name, kind, other):
            return f"Relationship: SPDXRef-File-{name} {kind} {other}\n"

        documents = {
            "app": ["PackageName: app-sources\n", file("main.c", "Apache-2.0", "main")],
            "zephyr": [
                "PackageName: hal-sources\nSPDXID: SPDXRef-hal\nPackageVersion: 1.2\n",
                "PackageDownloadLocation: git+https://example.com/hal@1\n",
                "ExternalRef: PACKAGE-MANAGER purl pkg:github/somebody/hal@1\n",
                file("hal.c", "(Apache-2.0 WITH LLVM-exception)", "hal-c"),
                file("other.c", "NOASSERTION", "other"),
                file("tool.c", "GPL-2.0-only", "tool"),
            ],
            "build": [
                "PackageName: kernel\n",
                file("libkernel.a", "NOASSERTION", "kernel"),
                related("kernel", "GENERATED_FROM",
                        "DocumentRef-zephyr:SPDXRef-File-hal-c"),
                related("kernel", "GENERATED_FROM",
                        "DocumentRef-zephyr:SPDXRef-File-other"),
                "PackageName: zephyr_final\n",
                file("zephyr/zephyr.elf", "NOASSERTION", "elf"),
                related("elf", "STATIC_LINK", "SPDXRef-File-kernel"),
                related("elf", "GENERATED_FROM",
                        "DocumentRef-app:SPDXRef-File-main"),
                "PackageName: tool\n",
                file("tool.elf", "NOASSERTION", "tool-elf"),
                related("tool-elf", "GENERATED_FROM",
                        "DocumentRef-zephyr:SPDXRef-File-tool"),
            ],
        }
        for name, parts in documents.items():
            text = "SPDXVersion: SPDX-2.3\n" + "".join(parts)
            (self.root / f"{name}.spdx").write_text(text)

        west = WestDocuments(self.root)
        self.assertEqual({("app", "./main.c", "Apache-2.0"), ("hal", "./other.c", None),
                          ("hal", "./hal.c", "Apache-2.0 WITH LLVM-exception")},
                         set(west.find_sources("./zephyr/zephyr.elf")))
        self.assertEqual({"versionInfo": "1.2", "downloadLocation": "git+https://example.com/hal@1",
                          "externalRefs": [{"referenceCategory": "PACKAGE-MANAGER", "referenceType": "purl",
                                            "referenceLocator": "pkg:github/somebody/hal@1"}]},
                         west.packages["hal"])

    def test_nuttx(self):
        """A program with the directories, the archives and the Make.dep of NuttX"""
        nuttx = self.build / "nuttx"
        tool = self.build / "apps/tool"
        linker = nuttx / "arch/cpu/src"
        for path, text in {
            self.source / "src/common/version.h": FILES["src/common/version.h"],
            self.source / "src/main.c": APACHE + "int start(void);\nint main(void) { return start(); }\n",
            nuttx / "sched/start.c": APACHE + '#include "start.h"\nint radio(void);\nint text(void);\nint tool(void);\n'
            "int removed(void);\nint nobody_calls_this(void) { return removed(); }\n"
            "int start(void) { return radio() + text() + tool() + ZERO; }\n",
            nuttx / "include/start.h": APACHE + '#define START_VERSION "3.4"\n#define ZERO 0\n',
            nuttx / "text/text.c": MIT + "int text(void) { return 0; }\n",
            nuttx / "text/removed.c": MIT + "int removed(void) { return 0; }\n",
            nuttx / "text/unused.c": MIT + "int unused(void) { return 0; }\n",
            nuttx / "vendor/radio.c": "int radio(void) { return 0; }\n",
            tool / "tool.c": APACHE + "int fast(void);\nint tool(void) { return fast(); }\n",
            tool / "fast.s": APACHE + ".text\n.globl fast\nfast: ret\n",
            linker / "Make.dep": "# Comment: this\nmain.o: \\\n ../../../../../source/src/main.c\n",
            nuttx / "sched/Make.dep": "start.o: start.c \\\n ../include/start.h\n\n",
            nuttx / "text/bin/Make.dep": "bin/text.o: text.c\nbin/removed.o: removed.c\nbin/unused.o: unused.c\n",
            tool / "Make.dep": "tool.c.apps.tool.o: tool.c\n",
            nuttx / ".config": 'CONFIG_TEXT_VERSION="1.2"\n',
        }.items():
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
        (nuttx / "staging").mkdir()
        for source, compiled, archive in (
                (self.source / "src/main.c", "main.o", None),
                (nuttx / "sched/start.c", "start.o", nuttx / "sched/libsched.a"),
                (nuttx / "text/text.c", "text.o", nuttx / "text/libtext.a"),
                (nuttx / "text/removed.c", "removed.o", nuttx / "text/libtext.a"),
                (nuttx / "text/unused.c", "unused.o", nuttx / "text/libtext.a"),
                (tool / "tool.c", "tool.c.apps.tool_2.o",
                 self.build / "apps/libapps.a"),
                (tool / "fast.s", "fast.s.apps.tool.o",
                 self.build / "apps/libapps.a"),
                (nuttx / "vendor/radio.c", "radio.o", nuttx / "vendor/libradio.a"),
                (nuttx / "text/unused.c", "unused.o", linker / "libarch.a"),
        ):
            result = run("cc", "-ffunction-sections", f"-I{nuttx}/include", "-c", source, "-o", compiled,
                         directory=linker)
            self.assertEqual(0, result.returncode, result.stdout)
            if archive:
                run("ar", "rcs", archive, compiled, directory=linker)
        for archive in (nuttx / "sched/libsched.a", nuttx / "text/libtext.a", self.build / "apps/libapps.a"):
            shutil.copy(archive, nuttx / "staging")
        archives = [nuttx / name for name in ("staging/libsched.a", "staging/libtext.a", "staging/libapps.a",
                                              "vendor/libradio.a")]
        result = run("cc", "-Wl,-Map=../../../nuttx.map", "-Wl,--gc-sections", "-o", "../../../nuttx", "main.o",
                     *archives, directory=linker)
        self.assertEqual(0, result.returncode, result.stdout)
        self.licenses.write_text(LICENSES + """
[component nuttx]
nuttx = nuttx
license = Apache-2.0
supplier = Somebody
url = https://example.com/nuttx

[component apps]
nuttx = apps
license = Apache-2.0
supplier = Somebody
url = https://example.com/apps

[component text]
nuttx = nuttx/text
version_option = TEXT_VERSION
license = MIT
supplier = Somebody
url = https://github.com/somebody/text

[component header]
nuttx = nuttx/include
version_file = start.h
version_macro = START_VERSION
license = Apache-2.0
supplier = Somebody
url = https://example.com/header

[component missing]
nuttx = missing
license = MIT
supplier = Somebody
url = https://example.com/missing

[file nuttx/vendor/*.a]
license = MIT
reason = It is in the text of the license
""")

        def create(message=None):
            result = run(sys.executable, SCRIPTS / "nuttx.py", "--source", self.source, "--build", self.build,
                         "--licenses", self.licenses, "--name", "firmware", "--output", self.output)
            self.assertEqual(
                bool(message), result.returncode != 0, result.stdout)
            self.assertIn(message or "", result.stdout)

        create()
        document = json.loads(self.output.read_text())
        self.assertEqual({"./src/main.c": "Apache-2.0", "./nuttx/sched/start.c": "Apache-2.0",
                          "./header/start.h": "Apache-2.0", "./text/text.c": "MIT",
                          "./apps/tool/tool.c": "Apache-2.0", "./apps/tool/fast.s": "Apache-2.0",
                          "./nuttx/vendor/libradio.a": "MIT"},
                         {file["fileName"]: file["licenseConcluded"] for file in document["files"]})
        packages = {package["name"]: package for package in document["packages"]}
        self.assertEqual("1.2", packages["text"]["versionInfo"])
        self.assertEqual("3.4", packages["header"]["versionInfo"])
        self.assertNotIn("missing", packages)
        self.check()

        (nuttx / "text/bin/Make.dep").write_text("")
        create("text.o is in the firmware, but no Make.dep has it")

    def test_firmware(self):
        """The complete script, with a west and a ninja that only write what they are told"""
        crypto = self.root / "modules" / "crypto"
        for path, text in {
            self.source / "src/common/version.h": FILES["src/common/version.h"],
            self.source / "src/main.c": APACHE,
            self.source / "src/main.h": APACHE,
            self.source / "other/unused.h": MIT,
            crypto / "aes.c": MIT,
            crypto / "aes.h": MIT,
            crypto / "unused.h": MIT,
            self.build / "crypto/aes.c.obj": "",
            self.build / "zephyr/zephyr.elf": "elf",
            crypto / "radio.a": "!<arch>",
            # The linker took something from the first library, and nothing from the second one
            self.build / "zephyr/zephyr.map": f"{crypto}/radio.a(radio.o)\nLOAD {crypto}/unused.a\n",
            self.build / "zephyr_modules.txt": f'"crypto":"{crypto}":""\n',
            self.build / "CMakeCache.txt": f"BOARD:STRING=a/b\nZEPHYR_BASE:PATH={self.root}/zephyr\n"
            f"CMAKE_HOME_DIRECTORY:INTERNAL={self.source}\n"
            "CMAKE_C_COMPILER:FILEPATH=/opt/sdk/bin/cc\n",
            self.build / "spdx/app.spdx":
                "PackageName: app-sources\nFileName: ./src/main.c\nSPDXID: SPDXRef-main\n"
                "LicenseConcluded: Apache-2.0\n",
            self.build / "spdx/zephyr.spdx": "PackageName: crypto-sources\nPackageVersion: 1.2\n",
            # It only knows the object of the library
            self.build / "spdx/build.spdx":
                "PackageName: zephyr_final\n"
                "FileName: ./zephyr/zephyr.elf\nSPDXID: SPDXRef-elf\nLicenseConcluded: NOASSERTION\n"
                "FileName: ./crypto/aes.c.obj\nSPDXID: SPDXRef-object\nLicenseConcluded: NOASSERTION\n"
                "Relationship: SPDXRef-elf GENERATED_FROM DocumentRef-app:SPDXRef-main\n"
                "Relationship: SPDXRef-elf STATIC_LINK SPDXRef-object\n",
            self.root / "bin/west": "#!/bin/sh\n",
            self.root / "bin/ninja": f'#!/bin/sh\ncat "{self.root}/deps"\n',
        }.items():
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
        for name in ("west", "ninja"):
            (self.root / "bin" / name).chmod(0o755)

        def dependencies(target, *files):
            lines = [
                f"{target}: #deps {len(files)}, deps mtime 1 (VALID)", *(f"    {path}" for path in files)]
            return "\n".join(lines) + "\n"

        main = dependencies(
            "main.c.obj", self.source / "src/main.c", self.source / "src/main.h")
        aes = dependencies("crypto/aes.c.obj",
                           crypto / "aes.c", crypto / "aes.h")
        unused = dependencies(
            "unused.c.obj", crypto / "unused.c", crypto / "unused.h")
        environment = {**os.environ,
                       "PATH": f"{self.root}/bin:{os.environ['PATH']}"}

        def create():
            return run(sys.executable, SCRIPTS / "zephyr.py", "--source", self.source, "--build", self.build,
                       "--licenses", self.licenses, "--output", self.output, environment=environment)

        (self.root / "deps").write_text("\n".join((main, aes, unused)))
        result = create()
        self.assertEqual(0, result.returncode, result.stdout)
        files = {file["fileName"]: file["licenseConcluded"]
                 for file in json.loads(self.output.read_text())["files"]}
        self.assertEqual({"./src/main.c": "Apache-2.0", "./src/main.h": "Apache-2.0",
                          "./crypto/aes.c": "MIT", "./crypto/aes.h": "MIT", "./crypto/radio.a": "NOASSERTION"}, files)
        self.check("crypto/radio.a: the license is not known")

        # Somebody has read the license of the library of the module
        self.licenses.write_text(
            LICENSES + "[file crypto/radio.a]\nlicense = MIT\nreason = A test\n")
        self.assertEqual(0, create().returncode)
        self.check()

        # The file for the board also has the images. They are in directories.
        images = self.build / "modules/ocre/ocre-core/var/lib/ocre/images"
        for name in ("names", "layers/1234", "sha256-1234/manifest"):
            (images / name).parent.mkdir(parents=True, exist_ok=True)
            (images / name).write_text(name)
        self.licenses.write_text(
            LICENSES + "[file */images/*]\nlicense = MIT\nreason = A test\n")
        for name in ("merged.hex", "merged.bin"):
            with self.subTest(name):
                merged = self.build / "zephyr" / name
                merged.write_text(name)
                result = create()
                self.assertEqual(0, result.returncode, result.stdout)
                document = json.loads(self.output.read_text())
                self.assertEqual(
                    name, document["packages"][0]["packageFileName"])
                self.assertEqual({"names", "layers/1234", "sha256-1234/manifest"},
                                 {file["fileName"].partition("/images/")[2] for file in document["files"]
                                  if "/images/" in file["fileName"]})
                merged.unlink()

        # If nobody knows it, it must not be missing in silence
        self.output.unlink()
        (self.root / "deps").write_text("\n".join((main, unused)))
        result = create()
        self.assertNotEqual(0, result.returncode)
        self.assertIn("aes.c.obj is in the firmware, but neither",
                      result.stdout)
        self.assertFalse(self.output.exists())

    def test_configuration(self):
        """The real one can be read, and what it says about this repository exists"""
        licenses = Licenses()
        root = SCRIPTS.parents[1]
        for expression in licenses.accepted:
            for name in expression.split(" WITH "):
                self.assertTrue((SCRIPTS / f"texts/{name}.txt").exists(), name)
        for component in licenses.components.values():
            if "path" in component:
                self.assertTrue((root / component["path"]).is_dir())
        for name, values in licenses.files.items():
            self.assertTrue(licenses.accepts(values["license"], name), name)
            if name.startswith("src/"):
                self.assertTrue(list(root.glob(name)), name)


if __name__ == "__main__":
    if not shutil.which("readelf"):
        sys.exit("This needs binutils")
    unittest.main()
