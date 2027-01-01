# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""The pages that come from the Ocre SDK, and the check that each sample has a page. RenderDocs.md explains both.

The text is in the submodule ocre-sdk, so each page describes the version that is there. The file in docs with the same
name only tells the readers on GitHub where the page is.
"""

import os
import re
from pathlib import Path
from urllib.parse import quote, unquote

GITHUB = "https://github.com/project-ocre/ocre-runtime/blob/main"
SDK_GITHUB = "https://github.com/project-ocre/ocre-sdk/blob/main"

# Where the pages of the samples are in docs: the ones of the SDK, and the ones of src/samples
CONTAINER_SAMPLES = "containers/samples"
FIRMWARE_SAMPLES = "building/samples"
# The table with all of them
OVERVIEW = f"{CONTAINER_SAMPLES}/README"

# In the first three, code and comments, nothing is a link. In the fourth one, "image" is there if it is a picture. The
# last one has the forms that GitHub also knows, but this script does not.
CODE_OR_LINK = re.compile(r"^ *(?P<fence>```+|~~~+).*?^ *(?P=fence) *$"
                          r"|(?P<ticks>`+)(?!`).*?(?<!`)(?P=ticks)(?!`)"
                          r"|<!--.*?-->"
                          r"|(?P<image>!\[[^\]\n]*)?\]\((?P<target>[^)\s<]+)"
                          r"|(?P<other><(?:a|img)\s|^ *\[[^\]\n]+\]:\s|\]\(\s*<)", re.DOTALL | re.MULTILINE)


def heading_anchors(text):
    """The names of the headings of a Markdown file in a link, as on GitHub"""
    anchors = set()
    # A line of a program can also begin with #
    text = re.sub(r"(?ms)^ *(```+|~~~+).*?^ *\1", "", text)
    for heading in re.findall(r"^#+ (.*?) *$", text, re.MULTILINE):
        heading = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", heading)
        name = anchor = re.sub(
            r"[^\w -]", "", heading.lower()).replace(" ", "-")
        # If there are several with the same text
        number = 0
        while anchor in anchors:
            number += 1
            anchor = f"{name}-{number}"
        anchors.add(anchor)
    return anchors


def sample_pages(docs, directory):
    """The names of the samples that have a page in this directory of docs"""
    return {path.stem for path in (docs / directory).glob("*.md")} - {"README"}


def find_pages(docs):
    """The pages that come from the SDK, each one with its file there"""
    pages = {"using/cli/ocre-image": "docs/ocre-image.md"}
    for name in sorted(sample_pages(docs, CONTAINER_SAMPLES)):
        pages[f"{CONTAINER_SAMPLES}/{name}"] = f"samples/{name}/README.md"
    return pages


def find_in_sdk(sdk, name):
    path = sdk / name
    if not (sdk / "CMakeLists.txt").exists():
        raise FileNotFoundError(
            f"There is no Ocre SDK in {sdk}. Get it with: git submodule update --init ocre-sdk")
    if not path.exists():
        raise FileNotFoundError(
            f"The Ocre SDK has no {path}. Each sample needs this file. Is the submodule ocre-sdk the right version?")
    return path


def read_sdk_page(docs, sdk, page):
    """The text of a page of the SDK, with links that are right in docs"""
    pages = find_pages(docs)
    path = find_in_sdk(sdk, pages[page])

    errors = []

    def relative(target):
        return Path(os.path.relpath(target, (docs / page).parent)).as_posix()

    def convert(target, is_image):
        file, separator, anchor = target.partition("#")
        end = separator + anchor
        # There, a link to one of our pages is an address, because the SDK can be read without Ocre
        if file.startswith(f"{GITHUB}/docs/") and file.endswith(".md"):
            return relative(docs / file.removeprefix(f"{GITHUB}/docs/")) + end
        # Another address, or a section of the same page
        if not file or re.match(r"[a-z]+:", file):
            return target

        there = Path(os.path.normpath(path.parent / unquote(file)))
        if not there.is_relative_to(sdk) or not there.is_file():
            errors.append(f"there is no file {target}")
            return target
        if is_image:
            return quote(relative(there))
        name = there.relative_to(sdk).as_posix()
        for other, source in pages.items():
            if source == name:
                return relative(docs / f"{other}.md") + end
        # Sphinx checks the headings of all the other links, but it does not see this file
        if anchor and there.suffix == ".md" and anchor not in heading_anchors(there.read_text(encoding="utf-8")):
            errors.append(f"there is no heading {target}")
        return f"{SDK_GITHUB}/{quote(name)}{end}"

    def replace(match):
        if match["other"]:
            errors.append(
                f"write links and pictures as [text](file), and not with {match['other'].strip()}")
        if not match["target"]:
            return match[0]
        return f"{match['image'] or ''}]({convert(match['target'], match['image'] is not None)}"

    text = CODE_OR_LINK.sub(replace, path.read_text(encoding="utf-8"))
    if errors:
        raise ValueError(f"{path}: {', '.join(errors)}")
    return text


def read_overview(docs):
    """The rows of the tables with all the samples: the path of each page from docs, and the images in its last column"""
    path = docs / f"{OVERVIEW}.md"
    rows = {}
    for link, rest in re.findall(r"^\| \[[^\]]*\]\(([^)#]*)\.md\)(.*)\|$", path.read_text(encoding="utf-8"), re.MULTILINE):
        page = os.path.relpath(path.parent / link, docs)
        rows[Path(page).as_posix()] = set(
            re.findall("`([^`]*)`", rest.rpartition("|")[2]))
    return rows


def check_samples(docs, sdk, firmware):
    """Returns what is wrong: a sample without a page, a page without a sample, or a wrong overview"""
    errors = []
    overview = read_overview(docs)
    expected = set()

    for directory, samples in ((CONTAINER_SAMPLES, find_in_sdk(sdk, "samples")), (FIRMWARE_SAMPLES, firmware)):
        names = {path.name for path in samples.iterdir() if path.is_dir()}
        pages = sample_pages(docs, directory)
        for name in sorted(names - pages):
            errors.append(
                f"the sample {samples / name} has no page docs/{directory}/{name}.md")
        for name in sorted(pages - names):
            errors.append(
                f"the page docs/{directory}/{name}.md has no sample {samples / name}")
        expected |= {f"{directory}/{name}" for name in names}

    for page in sorted(expected - overview.keys()):
        errors.append(f"docs/{OVERVIEW}.md does not have {page}.md")
    for page in sorted(overview.keys() - expected):
        errors.append(
            f"docs/{OVERVIEW}.md has {page}.md, which is not a sample")

    # A sample can have several programs, and each one is an image
    images = {}
    for name, program in re.findall(r"^\s*ocre_sample\(\s*samples/([^/)\s]+)(?:/([^)\s]+))?\s*\)",
                                    (sdk / "CMakeLists.txt").read_text(encoding="utf-8"), re.MULTILINE):
        images.setdefault(
            f"{CONTAINER_SAMPLES}/{name}", set()).add(program or name)
    for page in sorted(f"{CONTAINER_SAMPLES}/{name}" for name in sample_pages(docs, CONTAINER_SAMPLES)):
        if page in expected and page not in images:
            errors.append(
                f"{sdk / 'CMakeLists.txt'} has no ocre_sample() for {page}.md")
    for page, names in sorted(images.items()):
        if page in overview and overview[page] != names:
            errors.append(
                f"docs/{OVERVIEW}.md has other images for {page}.md than {', '.join(sorted(names))}")

    for page, file in find_pages(docs).items():
        if f"({SDK_GITHUB}/{file})" not in (docs / f"{page}.md").read_text(encoding="utf-8"):
            errors.append(f"docs/{page}.md has no link to {SDK_GITHUB}/{file}")
    return errors
