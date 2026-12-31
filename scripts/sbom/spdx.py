# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""An SBOM in the format SPDX 2.3, for the programs for Linux and for the firmware."""

import collections
import datetime
import hashlib
import json
import os
import pathlib
import re
import shlex
import subprocess

from licenses import CONFIGURATION, Licenses, find_copyrights, find_in_file, join, split

ROOT = pathlib.Path(__file__).resolve().parents[2]
HOMEPAGE = "https://github.com/project-ocre/ocre-runtime"

# prefix: what the names of its files start with
# package: what we know about it, with the names of SPDX
Component = collections.namedtuple("Component", "name path prefix package")


class SbomError(Exception):
    pass


def run(*command, directory=None):
    environment = dict(os.environ, LC_ALL="C")
    result = subprocess.run([str(argument) for argument in command], cwd=directory, env=environment, text=True,
                            errors="replace", stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if result.returncode:
        line = shlex.join(map(str, command))
        raise SbomError(f"{line}:\n{result.stdout}{result.stderr}")
    return result.stdout


def git(directory, *arguments):
    """The output of git, or None if this is not the root of a repository"""
    if not (directory / ".git").exists():
        return None
    return run("git", "-C", directory, *arguments).strip()


def read_cache(build):
    """The variables of CMake"""
    text = (build / "CMakeCache.txt").read_text(encoding="utf-8", errors="replace")
    return dict(re.findall(r"^([\w-]+):\w+=(.*)$", text, re.MULTILINE))


def find_libraries(path, directories=()):
    """The objects and the archives that the linker took, according to its map. The ones with a relative path are only in
    the result if there are directories for them."""
    if not path.exists():
        raise SbomError(
            f"There is no {path}. Use -DOCRE_SBOM=ON for the build.")
    text = path.read_text(encoding="utf-8", errors="replace")
    # This table has the shared libraries, each with the file that needs it in the same line
    table = r"^As-needed library included .*\n\n(?:.+\n)*"
    text = re.sub(table, "", text, flags=re.MULTILINE)
    objects = re.findall(r"^LOAD (\S.*\.o)$", text, re.MULTILINE)
    # An archive is in the list of the files also if nothing in it was necessary
    archives = re.findall(r"^(\S[^()\n]*\.a)\([^)\n]+\)", text, re.MULTILINE)
    libraries = set()
    for name in objects + archives:
        # With an absolute path, the directory does not matter
        found = [directory / name for directory in directories or [pathlib.Path("/")]
                 if os.path.isabs(name) or (directory / name).exists()]
        if found:
            libraries.add(pathlib.Path(os.path.realpath(found[0])))
        elif directories:
            raise SbomError(f"{path} has {name}, which does not exist")
    return libraries


def find_static_libraries(path, build, directories=()):
    """What the linker took from outside of the build: parts of the compiler and the C library"""
    return sorted(library for library in find_libraries(path, directories) if build not in library.parents)


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


class Sbom:
    def __init__(self, source, build, configuration=CONFIGURATION):
        self.source = source.resolve()
        self.build = build.resolve()
        self.cache = self._read_cache()
        self.licenses = Licenses(configuration, self.source)
        version = (self.source / "src/common/version.h").read_text()
        self.version = re.search(r'OCRE_VERSION_STRING "(.*)"', version)[1]
        self.components = self._find_components()
        self.components.append(Component("generated", self.build, "build", {
            "downloadLocation": "NOASSERTION",
            "supplier": "Organization: Project Ocre",
            "licenseDeclared": "NOASSERTION",
            "comment": "The files that the build creates",
        }))
        # A component can be in the directory of another one
        self.components.sort(
            key=lambda component: len(component.path.parts), reverse=True)
        self.packages = {}
        self.files = {}
        self.relationships = []
        self.extracted = {}
        self.unique = hashlib.sha256()

    def _read_cache(self):
        return read_cache(self.build)

    def _find_components(self):
        """The ones of licenses.conf"""
        components = []
        for name, values in self.licenses.components.items():
            if "nuttx" in values and "variable" not in values:
                continue
            if "variable" in values:
                # Only some builds have it
                if values["variable"] not in self.cache:
                    continue
                path = pathlib.Path(self.cache[values["variable"]]).resolve()
                prefix = name
            elif "fetched" in values:
                key = f"FETCHCONTENT_SOURCE_DIR_{values['fetched'].upper()}"
                base = self.cache.get("FETCHCONTENT_BASE_DIR")
                path = pathlib.Path(base or self.build / "_deps",
                                    f"{values['fetched']}-src")
                path = pathlib.Path(self.cache.get(key) or path).resolve()
                prefix = name
            else:
                path = self.source / values["path"]
                prefix = values["path"]
            components.append(
                Component(name, path, prefix, self._describe(name, path, values)))
        return components

    def _describe(self, name, path, values):
        package = {
            **self._find_version(name, path, values),
            "supplier": f"Organization: {values['supplier']}",
            "licenseDeclared": values["license"],
        }
        if "comment" in values:
            package["comment"] = values["comment"]
        return package

    @staticmethod
    def _read_version(path, values):
        """From a header, which has it as a string in a macro"""
        text = (path / values["version_file"]
                ).read_text(encoding="utf-8", errors="replace")
        found = re.search(
            rf'^#define\s+{values["version_macro"]}\s+"([^"]+)"', text, re.MULTILINE)
        if not found:
            raise SbomError(
                f"There is no {values['version_macro']} in {path / values['version_file']}")
        return found[1]

    def _find_version(self, name, path, values):
        """The commit that was used, for the components in a repository"""
        url = values["url"]
        version = values.get("version")
        if "version_file" in values:
            version = self._read_version(path, values)
        commit = git(path, "rev-parse", "HEAD")
        result = {"downloadLocation": url}
        if commit:
            version = git(path, "tag", "--points-at",
                          "HEAD").partition("\n")[0] or commit
            result["downloadLocation"] = f"git+{url}@{commit}"
            changed = git(path, "status", "--porcelain",
                          "--untracked-files=no", "--ignore-submodules")
            result["sourceInfo"] = f"Commit {commit}"
            if changed:
                result["sourceInfo"] += ", with changes"
        if name == "ocre":
            version = self.version
        if version:
            result["versionInfo"] = version
        repository = re.fullmatch(r"https://github\.com/([^/]+/[^/]+)", url)
        if repository:
            purl = f"pkg:github/{repository[1].lower()}"
            # Something that exists there, so that others can find the version: a commit or a tag
            tag = values.get("tag", "{version}").replace(
                "{version}", version) if version else None
            if commit or tag:
                purl += f"@{commit or tag}"
            result["externalRefs"] = [{"referenceCategory": "PACKAGE-MANAGER", "referenceType": "purl",
                                       "referenceLocator": purl}]
        return result

    def add_relationship(self, element, kind, related):
        self.relationships.append(
            {"spdxElementId": element, "relationshipType": kind, "relatedSpdxElement": related})

    def _add_package(self, kind, name, package):
        identifier = f"SPDXRef-{kind}-{re.sub(r'[^A-Za-z0-9.-]', '-', name)}"
        return self.packages.setdefault(identifier, {
            "SPDXID": identifier,
            "name": name,
            "downloadLocation": "NOASSERTION",
            "filesAnalyzed": False,
            "copyrightText": "NOASSERTION",
            **package,
        })

    def find_component(self, path):
        for component in self.components:
            if component.path in path.parents:
                return None if self._is_of_others(component, path) else component
        return None

    def _is_of_others(self, component, path):
        """A file of another project, which has no section yet. It must not look as if it was from us."""
        if component.name == "generated":
            downloads = pathlib.Path(self.cache.get(
                "FETCHCONTENT_BASE_DIR") or self.build / "_deps").resolve()
            return downloads in path.parents
        if component.path != self.source:
            return False
        return any(any(directory.glob("LICENSE*")) or any(directory.glob("COPYING*"))
                   for directory in path.parents if self.source in directory.parents)

    def _add_file(self, path, license):
        """The ID of a file in the SBOM"""
        if path in self.files:
            return self.files[path]["SPDXID"]
        component = self.find_component(path)
        if not component:
            raise SbomError(
                f"{path} is in the program, but it does not belong to any component of licenses.conf")

        data = path.read_bytes()
        name = (pathlib.PurePosixPath(component.prefix) /
                path.relative_to(component.path)).as_posix()
        found = [license] if license else find_in_file(data)
        rule = self.licenses.find_file(name) or {}
        copyrights = [rule["copyright"]] if "copyright" in rule else find_copyrights(
            data.decode("utf-8", "replace"))
        identifier = hashlib.sha256(name.encode()).hexdigest()[:16]
        concluded = self.licenses.of_file(name, found) or "NOASSERTION"
        if concluded != "NOASSERTION" and found and concluded != join(found):
            # The lines are wrong, and often not valid for SPDX either
            found = []
        file = {
            "SPDXID": f"SPDXRef-File-{identifier}",
            "fileName": f"./{name}",
            "checksums": [
                {"algorithm": algorithm.upper(),
                 "checksumValue": hashlib.new(algorithm, data).hexdigest()}
                for algorithm in ("sha1", "sha256")
            ],
            "licenseConcluded": concluded,
            "licenseInfoInFiles": sorted({part for expression in found for part in split(expression)}) or ["NONE"],
            "copyrightText": "\n".join(copyrights) or "NOASSERTION",
        }
        self.files[path] = file
        for part in split(file["licenseConcluded"]):
            # A license that is not in the list of SPDX, so the document has to say what it is
            if part.startswith("LicenseRef-"):
                self.extracted.setdefault(
                    part, self.licenses.describe(part, name, path))
        package = self._add_package("Component", component.name, {
            "primaryPackagePurpose": "SOURCE", **component.package, **self._find_notices(component.path),
            "filesAnalyzed": True, "hasFiles": []})
        package["hasFiles"].append(file["SPDXID"])
        return file["SPDXID"]

    @staticmethod
    def _find_notices(directory):
        """The Apache License wants that everybody who gets the program also gets this file"""
        notices = [path.read_text(encoding="utf-8", errors="replace").strip()
                   for path in sorted(directory.glob("NOTICE*")) if path.suffix in ("", ".txt", ".md")]
        return {"attributionTexts": notices} if notices else {}

    def _add_library(self, path, kind, program):
        """A part of the compiler or of the distribution"""
        path = pathlib.Path(path)
        rule = self.licenses.find_library(path.name)
        if not rule:
            raise SbomError(
                f"{program} uses the library {path}, which is not in licenses.conf")
        if rule["license"].startswith("LicenseRef-"):
            self.extracted[rule["license"]] = self.licenses.describe(
                rule["license"], path.name, path)
        package = {
            "supplier": "NOASSERTION",
            "licenseConcluded": rule["license"],
            "licenseDeclared": rule["license"],
            "primaryPackagePurpose": "LIBRARY",
            "comment": rule["reason"],
        }
        if kind == "STATIC_LINK":
            # This usually has the version
            package["sourceInfo"] = f"From {path.parent}"
        return self._add_package("Library", rule["name"], package)

    def add_program(self, program, files, static_libraries, shared_libraries=()):
        """The files are a dictionary, with the license of each one if it is already known"""
        self.unique.update(program.read_bytes())
        package = self._add_package("Program", program.name, {
            "versionInfo": self.version,
            "supplier": "Organization: Project Ocre",
            "licenseDeclared": "NOASSERTION",
            "primaryPackagePurpose": "APPLICATION",
        })
        identifiers = {self._add_file(path, license)
                       for path, license in sorted(files.items())}
        for identifier in sorted(identifiers):
            self.add_relationship(
                package["SPDXID"], "GENERATED_FROM", identifier)
        for component in list(self.packages.values()):
            if not identifiers.isdisjoint(component.get("hasFiles", ())):
                self.add_relationship(
                    package["SPDXID"], "STATIC_LINK", component["SPDXID"])
        licenses = [file["licenseConcluded"]
                    for file in self.files.values() if file["SPDXID"] in identifiers]
        for kind, paths in (("STATIC_LINK", static_libraries), ("DYNAMIC_LINK", shared_libraries)):
            libraries = {library["SPDXID"]: library for library in (
                self._add_library(path, kind, program) for path in paths)}
            for identifier, library in libraries.items():
                self.add_relationship(package["SPDXID"], kind, identifier)
                if kind == "STATIC_LINK":
                    licenses.append(library["licenseConcluded"])
        # Everything that is in it
        package["licenseConcluded"] = self._join_licenses(licenses)
        return package

    @staticmethod
    def _join_licenses(licenses):
        if "NOASSERTION" in licenses:
            return "NOASSERTION"
        return join({part for license in licenses
                     for part in ([license] if re.search(r"\bOR\b|\(", license) else license.split(" AND "))})

    def create(self, name, package_file=None):
        """The document for something with all the programs"""
        programs = [package for package in self.packages.values()
                    if package["primaryPackagePurpose"] == "APPLICATION"]
        main = {
            "versionInfo": self.version,
            "supplier": "Organization: Project Ocre",
            "homepage": HOMEPAGE,
            "licenseDeclared": "Apache-2.0",
            "licenseConcluded": self._join_licenses([program["licenseConcluded"] for program in programs]),
            "primaryPackagePurpose": "INSTALL",
        }
        if package_file:
            main["packageFileName"] = package_file.name
            main["checksums"] = [{"algorithm": "SHA256",
                                  "checksumValue": sha256(package_file)}]
        main = self._add_package("Package", name, main)
        for program in programs:
            self.add_relationship(
                main["SPDXID"], "CONTAINS", program["SPDXID"])
        self.add_relationship("SPDXRef-DOCUMENT", "DESCRIBES", main["SPDXID"])

        files = {file["SPDXID"]: file for file in self.files.values()}
        for package in self.packages.values():
            if "hasFiles" not in package:
                continue
            contained = [files[identifier]
                         for identifier in package["hasFiles"]]
            checksums = sorted(file["checksums"][0]["checksumValue"]
                               for file in contained)
            package["packageVerificationCode"] = {
                "packageVerificationCodeValue": hashlib.sha1("".join(checksums).encode()).hexdigest()}
            package["licenseConcluded"] = self._join_licenses(
                [file["licenseConcluded"] for file in contained])
            package["licenseInfoFromFiles"] = sorted({license for file in contained
                                                      for license in file["licenseInfoInFiles"]})

        title = f"{name}-{self.version}"
        epoch = os.environ.get("SOURCE_DATE_EPOCH")
        now = datetime.datetime.now(datetime.timezone.utc)
        if epoch:
            now = datetime.datetime.fromtimestamp(int(epoch), now.tzinfo)
        document = {
            "spdxVersion": "SPDX-2.3",
            "dataLicense": "CC0-1.0",
            "SPDXID": "SPDXRef-DOCUMENT",
            "name": title,
            # It does not have to exist, only to be unique
            "documentNamespace": f"{HOMEPAGE}/sbom/{title}-{self.unique.hexdigest()[:32]}",
            "creationInfo": {
                "created": now.strftime("%Y-%m-%dT%H:%M:%SZ"),
                "creators": ["Organization: Project Ocre", f"Tool: ocre-runtime-sbom-{self.version}"],
            },
            "packages": sorted(self.packages.values(), key=lambda package: package is not main),
            "files": sorted(files.values(), key=lambda file: file["fileName"]),
            "relationships": self.relationships,
        }
        if self.extracted:
            document["hasExtractedLicensingInfos"] = [
                {"licenseId": license, "name": license.partition("-")[2],
                 "extractedText": text}
                for license, text in self.extracted.items()]
        return document


def write(document, path):
    path.parent.mkdir(parents=True, exist_ok=True)
    text = json.dumps(document, indent=2, ensure_ascii=False)
    path.write_text(text + "\n", encoding="utf-8")
    print(f"{path}: {len(document['files'])} files")
