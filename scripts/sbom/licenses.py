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

# The end is for the comments that finish in the same line
TAG = re.compile(
    rb"SPDX-License-Identifier:[ \t]*(.+?)[ \t]*(?:\*/|-->)?[ \t]*\r?$", re.MULTILINE)


class LicenseError(Exception):
    pass


def find_in_file(data):
    """The licenses in the SPDX lines of a file, without repetitions"""
    return list(dict.fromkeys(tag.decode("utf-8", "replace") for tag in TAG.findall(data)))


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

    def of_file(self, name, found):
        """The license of a file, or None. Usually, it is the one that the lines for SPDX in the file have"""
        rule = self._find(self.files, name)
        expression = join(found) if found else None
        # Somebody has read the file. If its lines are wrong, the rule has to say which ones, so that it ends when they
        # are corrected.
        if rule and rule.get("instead_of") == expression:
            return rule["license"]
        return expression

    def describe(self, name):
        """The text of the license of a file with an exception, or at least what we know about it"""
        rule = self._find(self.exceptions, name)
        if rule and "text" in rule:
            return (self.root / rule["text"]).read_text(encoding="utf-8")
        return rule and rule["reason"]

    def find_library(self, name):
        """What we know about a file that comes from the compiler or from the distribution"""
        return self._find(self.libraries, name)

    def accepts(self, expression, name=None):
        """If we can use this license, for the file with this name"""
        if name:
            rule = self._find(self.exceptions, name)
            if rule and rule["license"] == expression:
                return True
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
            result = self._all(tokens) or result
        return result

    def _all(self, tokens):
        result = self._one(tokens)
        while tokens and tokens[0] == "AND":
            tokens.pop(0)
            result = self._one(tokens) and result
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
        return token in self.accepted
