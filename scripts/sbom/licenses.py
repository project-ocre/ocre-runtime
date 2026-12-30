# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""What we know about the licenses of the source files. It is in licenses.conf."""

import configparser
import fnmatch
import pathlib
import re

CONFIGURATION = pathlib.Path(__file__).with_name("licenses.conf")

# The ones of SPDX, without the line for the copyright, and the others that are not in the source code
TEXTS = CONFIGURATION.with_name("texts")

# The end is for the comments that finish in the same line
TAG = re.compile(
    rb"SPDX-License-Identifier:[ \t]*(.+?)[ \t]*(?:\*/|-->)?[ \t]*\r?$", re.MULTILINE)

# Somebody has the copyright. It is not a part of the text of a license, such as "the above copyright notice" or "THE
# COPYRIGHT HOLDERS".
COPYRIGHT = re.compile(
    r"(?:SPDX-FileCopyrightText:|Copyright (?=\(c\)|©|\d)|"
    r"(?-i:(?:Copyright (?=[A-Z])|copyright (?=[A-Z][a-z]))(?!Holder|Notice|Owner))).*?"
    r"(?=\s*(?:\*/)?\s*$)", re.IGNORECASE | re.MULTILINE)

# If the line only has years, the name is in the next one. If it ends in the middle, there are more names there.
ONLY_YEARS = re.compile(r"\D*[\d\s,-]+")
GOES_ON = re.compile(r".*(?:,|\b(?:and|by|or|of))", re.IGNORECASE)
NEXT_LINE = re.compile(
    r"[ \t]*\r?\n[ \t]*[*#/;]*[ \t]*((?!(?i:SPDX|Copyright|Licensed|Permission))[A-Za-z(].*?)(?=[ \t]*(?:\*/)?[ \t]*\r?$)",
    re.MULTILINE)

# These comments end with their line, so the next one only belongs to them with the same mark. The others end with "*/",
# which NEXT_LINE does not accept before the end of the line.
LINE_COMMENT = re.compile(r"(?<!:)//|^[ \t]*[#;]")


class LicenseError(Exception):
    pass


def find_in_file(data):
    """The licenses in the SPDX lines of a file, without repetitions"""
    return list(dict.fromkeys(tag.decode("utf-8", "replace") for tag in TAG.findall(data)))


def find_copyrights(text):
    """The lines with a copyright, without repetitions"""
    result = []
    for match in COPYRIGHT.finditer(text):
        line = match[0]
        end = match.end()
        comment = LINE_COMMENT.search(
            text[text.rfind("\n", 0, match.start()) + 1:match.start()])
        mark = comment[0].strip() if comment else ""
        while ONLY_YEARS.fullmatch(line) or GOES_ON.fullmatch(line):
            name = NEXT_LINE.match(text, end)
            if not name or not name[0].lstrip().startswith(mark):
                break
            line += f" {name[1]}"
            end = name.end()
        result.append(line)
    return list(dict.fromkeys(result))


def join(expressions):
    """One expression for the files that have any of these ones"""
    expressions = sorted(set(expressions))
    if len(expressions) == 1:
        return expressions[0]
    return " AND ".join(f"({expression})" if re.search(r"\b(AND|OR)\b", expression) else expression
                        for expression in expressions)


def split(expression):
    """The licenses of an expression, each one with its exception"""
    names = re.split(r"\s+(?:AND|OR)\s+|[()]", expression)
    return [" ".join(name.split()) for name in names if name.strip()]


class Licenses:
    def __init__(self, path=CONFIGURATION, root=CONFIGURATION.parents[2]):
        self.root = root
        parser = configparser.ConfigParser(
            delimiters=("=",), interpolation=None)
        parser.optionxform = str
        with open(path, encoding="utf-8") as file:
            parser.read_file(file)

        self.accepted = dict(parser["accepted"])
        self.components = {}
        self.libraries = {}
        self.files = {}
        self.exceptions = {}
        kinds = {"component": self.components, "library": self.libraries, "file": self.files,
                 "exception": self.exceptions}
        for section in parser.sections():
            kind, _, name = section.partition(" ")
            if kind in kinds:
                kinds[kind][name] = dict(parser[section])
            elif section != "accepted":
                raise LicenseError(f"{path}: unknown section '{section}'")

        for name, reason in self.accepted.items():
            if not reason:
                raise LicenseError(f"{path}: there is no reason for '{name}'")
        for kind in ("file", "exception", "library"):
            for name, values in kinds[kind].items():
                for key in ("license", "reason"):
                    if not values.get(key):
                        raise LicenseError(
                            f"{path}: there is no {key} for '{name}'")

    @staticmethod
    def _find(rules, name):
        for pattern, values in rules.items():
            if fnmatch.fnmatchcase(name, pattern):
                return values
        return None

    def find_file(self, name):
        """What somebody has written about a file, because its own lines are missing or wrong"""
        return self._find(self.files, name)

    def of_file(self, name, found):
        """The license of a file, or None. Usually, it is the one that the lines for SPDX in the file have"""
        rule = self.find_file(name)
        expression = join(found) if found else None
        # Somebody has read the file. If its lines are wrong, the rule has to say which ones, so that it ends when they
        # are corrected.
        if rule and rule.get("instead_of") == expression:
            return rule["license"]
        return expression

    def describe(self, license, name, path):
        """The text of a license that is not in the list of SPDX, for this file or library"""
        rule = self._find(self.exceptions, name) or self.find_library(
            path.name) or {}
        if "text" in rule:
            # In this repository, or next to the file, or in the compiler that the library belongs to
            for directory in (self.root, *path.parents):
                text = directory / rule["text"]
                if text.is_file():
                    return text.read_text(encoding="utf-8")
            raise LicenseError(
                f"There is no {rule['text']}, with the text of {license}, for {path}")
        text = TEXTS / f"{license}.txt"
        if text.is_file():
            return text.read_text(encoding="utf-8")
        if rule:
            raise LicenseError(f"There is no text of {license}, for {path}")
        # The check of the licenses fails later
        return "Check the files with this license"

    def find_library(self, name):
        """What we know about a file that comes from the compiler or from the distribution"""
        return self._find(self.libraries, name)

    def accepts(self, expression, name=None):
        """If we can use this license, for the file with this name"""
        return self.choose(expression, name) is not None

    def choose(self, expression, name=None):
        """The licenses that we have to comply with, or None. If there is a choice, it is the first one that is accepted"""
        if name:
            rule = self._find(self.exceptions, name)
            if rule and rule["license"] == expression:
                return frozenset(split(expression))
        tokens = re.findall(r"[()]|[^\s()]+", expression)
        result = self._any(tokens)
        if tokens:
            raise LicenseError(f"'{expression}' is not a license expression")
        return result

    # AND is stronger than OR, and WITH is stronger than AND

    def _any(self, tokens):
        result = self._all(tokens)
        while tokens and tokens[0] == "OR":
            tokens.pop(0)
            other = self._all(tokens)
            result = other if result is None else result
        return result

    def _all(self, tokens):
        result = self._one(tokens)
        while tokens and tokens[0] == "AND":
            tokens.pop(0)
            other = self._one(tokens)
            result = None if None in (result, other) else result | other
        return result

    def _one(self, tokens):
        token = tokens.pop(0) if tokens else ""
        if token == "(":
            result = self._any(tokens)
            if not tokens or tokens.pop(0) != ")":
                raise LicenseError("There is no ')' in a license expression")
            return result
        if token in ("", ")", "AND", "OR", "WITH"):
            raise LicenseError(f"Unexpected '{token}' in a license expression")
        if tokens and tokens[0] == "WITH":
            tokens.pop(0)
            if not tokens:
                raise LicenseError("Unexpected end of a license expression")
            token = f"{token} WITH {tokens.pop(0)}"
        return frozenset((token,)) if token in self.accepted else None
