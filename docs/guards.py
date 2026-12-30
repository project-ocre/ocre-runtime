# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""The markers for text that is only for some of the readers. RenderDocs.md explains how to write them.

The website and GitHub show everything. The manual pages of each mode, and the tests of each target, take only what
is for them.
"""

import re

# The two modes on Linux, the Ocre SDK, the other systems, and what is only useful where all of them are together
NAMES = {"daemon", "daemonless", "sdk", "nuttx", "zephyr", "website"}

MARKER = re.compile(r"<!-- (?:only: ([^>]*?)|(end)) -->")
END = "<!-- end -->"
# Something that somebody wrote as a marker, but that is none, such as "<!-- only daemon -->". Everybody would get the text.
ALMOST = re.compile(r"<!--\s*(only|end)\b", re.IGNORECASE)


def select(text, reader):
    """Returns the text for one of the names above: without the markers, and without what is only for the others"""
    result = []
    # The line of the marker that began a block, and if the reader gets the block
    block = None
    keep = True
    is_code = False
    # Which columns of the current table are for the reader
    columns = None
    lines = text.split("\n")

    def fail(number, reason):
        raise ValueError(f"line {number}: {reason}: {lines[number - 1]}")

    def is_for_reader(number, names):
        names = {name.strip() for name in names.split(",")}
        if not names <= NAMES:
            fail(number, "unknown name in a marker, the known ones are " +
                 ", ".join(sorted(NAMES)))
        return reader in names

    for number, line in enumerate(lines, 1):
        if line.startswith("```"):
            is_code = not is_code
        if not is_code and ALMOST.search(MARKER.sub("", line)):
            fail(number, "wrong marker")

        marker = MARKER.fullmatch(line.strip())
        if marker and marker[2]:
            if not block:
                fail(number, "an end without a beginning")
            block, keep = None, True
            continue
        if marker:
            if block:
                fail(number, f"a marker inside of the one of line {block}")
            block, keep = number, is_for_reader(number, marker[1])
            continue
        if MARKER.search(line) and (block or is_code):
            fail(number, "a marker inside of a block or of code")
        if MARKER.match(line.strip()):
            fail(number, "GitHub shows a line that begins with a marker as HTML")
        if not keep:
            continue

        if not line.startswith("|"):
            columns = None
        elif columns is None:
            # In the first row, a marker is for its column
            columns = [is_for_reader(number, match[1]) if (match := MARKER.search(cell)) else True
                       for cell in cells(line)]
            line = re.sub(r" ?<!-- only: [^>]* -->", "", line)

        # At the end of a line, or of the last cell of a row, a marker is for this line
        match = re.search(r" ?<!-- only: ([^>]*?) -->( \|)?$", line)
        if match:
            if not is_for_reader(number, match[1]):
                continue
            line = line[:match.start()] + (match[2] or "")

        line = re.sub(r"<!-- only: ([^>]*?) -->(.*?)<!-- end -->",
                      lambda match: match[2] if is_for_reader(number, match[1]) else "", line)
        if MARKER.search(line):
            fail(number, "a marker without its end, or an end without a beginning")

        if columns is not None and not all(columns):
            wanted = [cell for cell, keeps in zip(
                cells(line), columns) if keeps]
            line = "|" + "|".join(wanted) + "|"
        result.append(line)

    if block:
        fail(block, "a marker without its end")

    # Do not leave several empty lines
    return re.sub(r"\n{3,}", "\n\n", "\n".join(result))


def cells(row):
    return re.split(r"(?<!\\)\|", row.strip())[1:-1]
