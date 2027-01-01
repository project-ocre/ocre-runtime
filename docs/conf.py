# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Configuration of Sphinx. Use it with the CMakeLists.txt of this directory, for the website, or with build_man.sh, for
# the manual pages.

import json
import re
import sys
from pathlib import Path
from xml.etree import ElementTree

from docutils import nodes
from pygments.lexers import get_lexer_by_name
from pygments.token import Error
from pygments.util import ClassNotFound
from sphinx import addnodes
from sphinx.transforms import SphinxTransform
from sphinx.util import logging
from sphinx.writers.manpage import ManualPageTranslator

DOCS = Path(__file__).resolve().parent
sys.path.insert(0, str(DOCS))

from guards import select  # noqa: E402
from sdk import GITHUB, check_samples, find_pages, heading_anchors, read_sdk_page  # noqa: E402

logger = logging.getLogger(__name__)

project = "Ocre"
author = "contributors to Project Ocre"
copyright = author
version = release = re.search(r'OCRE_VERSION_STRING "(.*)"',
                              (DOCS.parent / "src/common/version.h").read_text(encoding="utf-8"))[1]

extensions = ["breathe", "myst_parser", "sphinxcontrib.mermaid"]

# README.md is included by index.rst
exclude_patterns = ["README.md"]


# Pages of the Ocre SDK, each one with its file in the submodule ocre-sdk: the one of ocre-image, and the samples
SDK = DOCS.parent / "ocre-sdk"
SDK_PAGES = find_pages(DOCS)


def read_page(page):
    """The text of a page, with links to the other pages here"""
    if page in SDK_PAGES:
        return read_sdk_page(DOCS, SDK, page)
    return (DOCS / f"{page}.md").read_text(encoding="utf-8")


# Pages that are now a part of another one. Links of other websites still use their addresses.
MOVED_PAGES = {
    "contributing/BuildSystemLinux": "building/Linux",
    "contributing/BuildSystemNuttx": "building/Nuttx",
    "contributing/BuildSystemZephyr": "building/Zephyr",
    "containers/samples/modbus-client": "containers/samples/modbus-server",
}

# For each old page, the sections that are not in the new one with the same name
MOVED_SECTIONS = {
    "contributing/BuildSystemLinux": {
        "configuration": "building/Linux.html#build-options",
        "build-configuration": "building/Linux.html#other-options",
    },
    "contributing/BuildSystemNuttx": {
        "build-integration": "building/Nuttx.html#how-the-build-works",
        "build-script": "building/Nuttx.html#the-build-script",
        "changes-in-nuttx": "contributing/ChangesInNuttx.html",
        "nuttx-application": "building/Nuttx.html#the-nuttx-application",
        "sample-applications": "building/Nuttx.html#the-samples",
        "configuration": "building/Nuttx.html#build-options",
    },
    "contributing/BuildSystemZephyr": {
        "build-integration": "building/Zephyr.html#how-the-build-works",
        "west-project": "building/Zephyr.html#the-west-project",
        "changes-in-zephyr": "contributing/ChangesInZephyr.html",
        "zephyr-module": "building/Zephyr.html#the-module",
        "sample-applications": "building/Zephyr.html#the-module",
        "configuration": "building/Zephyr.html#build-options",
    },
}


# The manual pages of the packages for Linux, with "-t man", and "-t daemon" or "-t daemonless". They are the page of each
# program, and the pages of the virtual files, with the drivers that work on Linux. What is only for other readers is
# not there: check guards.py. With "-t sdk", it is only the page of ocre-image, which is in no package. manual_names has
# the name of each manual page, such as "ocre-vfs-timer(7)".
manual_names = {}

if tags.has("man"):  # noqa: F821, Sphinx defines it
    mode = next(name for name in ("daemon", "daemonless", "sdk")
                   if tags.has(name))  # noqa: F821
    how = "with the Ocre daemon" if mode == "daemon" else "without a daemon"
    if mode == "sdk":
        man_pages = [("using/cli/ocre-image", "ocre-image",
                      "build OCI images for Ocre, and push them", "", 1)]
    else:
        man_pages = [("using/cli/ocre", "ocre",
                      f"run containers, {how}", "", 1)]
        if mode == "daemon":
            man_pages.append(
                ("using/cli/ocred", "ocred", "the Ocre daemon", "", 8))
        man_pages += [
            ("using/vfs/README", "ocre-vfs",
             "virtual files for the containers of Ocre", "", 7),
            ("using/vfs/Mounting", "ocre-vfs-mounting",
             "how to give virtual files to a container of Ocre", "", 7),
        ]

        # The table with the differences between the systems says which drivers work on Linux
        for driver, linux in re.findall(r"^\| \[`(\w+)`\]\(drivers/\w+\.md#[\w-]+\) *\| *(\w+) *\|",
                                        (DOCS / "using/vfs/README.md").read_text(encoding="utf-8"), re.MULTILINE):
            if linux == "Yes":
                man_pages.append((f"using/vfs/drivers/{driver}", f"ocre-vfs-{driver}",
                                  f"the driver {driver} for the virtual files of Ocre", "", 7))

    manual_names = {
        page: f"{name}({section})" for page, name, _, _, section in man_pages}

    def manual_text(page):
        """What is in the manual page of a page"""
        try:
            text = select(read_page(page), mode)
        except ValueError as error:
            raise ValueError(f"{page}.md, {error}") from None

        # Only the ones of Linux are left
        for old, new in (("# Differences between the systems\n", "# On Linux\n"),
                         ("#differences-between-the-systems)", "#on-linux)")):
            text = text.replace(old, new)
        text = re.sub(r"\bOn Linux, (\w)",
                      lambda match: match[1].upper(), text)

        # Without the addresses of links, and without code. A program can use a function of another system.
        plain = re.sub(r"(?ms)^```.*?^```", "", text)
        plain = re.sub(r"\]\([^)]*\)", "]", plain)
        for line in plain.splitlines():
            if re.search(r"NuttX|Zephyr|[Mm]onolithic|MCUmgr|Kconfig|\bCONFIG_", line):
                raise ValueError(
                    f"{page}.md: this does not exist on Linux: {line}")
        return text

    manual_texts = {page: manual_text(page) for page in manual_names}
    manual_anchors = {page: heading_anchors(
        text) for page, text in manual_texts.items()}

    # Only these pages are read. The links to the other ones go to GitHub.
    extensions = ["myst_parser"]
    exclude_patterns = []
    include_patterns = [f"{page}.md" for page, *_ in man_pages]
    root_doc = man_pages[0][0]
    suppress_warnings = ["toc.not_included"]
    man_show_urls = True

html_theme = "furo"
html_title = "Ocre documentation"
html_static_path = ["_static"]
html_favicon = "_static/favicon.png"

# The colors are the ones of the logo. The links are a bit stronger, so they are easier to see.
html_theme_options = {
    "sidebar_hide_name": True,
    "light_logo": "logo.png",
    "dark_logo": "logo-dark.png",
    "light_css_variables": {
        "color-brand-primary": "#40524d",
        "color-brand-content": "#1f6f58",
    },
    "dark_css_variables": {
        "color-brand-primary": "#f0c617",
        "color-brand-content": "#f0c617",
    },
    # The logo of GitHub is in the page itself, so nothing comes from another server. It has the color of the text.
    "footer_icons": [
        {
            "name": "Ocre on GitHub",
            "url": "https://github.com/project-ocre/ocre-runtime",
            "html": """<svg stroke="currentColor" fill="currentColor" stroke-width="0" viewBox="0 0 16 16"><path
fill-rule="evenodd" d="M8 0C3.58 0 0 3.58 0 8c0 3.54 2.29 6.53 5.47 7.59.4.07.55-.17.55-.38
0-.19-.01-.82-.01-1.49-2.01.37-2.53-.49-2.69-.94-.09-.23-.48-.94-.82-1.13-.28-.15-.68-.52-.01-.53.63-.01
1.08.58 1.23.82.72 1.21 1.87.87 2.33.66.07-.52.28-.87.51-1.07-1.78-.2-3.64-.89-3.64-3.95
0-.87.31-1.59.82-2.15-.08-.2-.36-1.02.08-2.12 0 0 .67-.21 2.2.82.64-.18 1.32-.27 2-.27.68 0 1.36.09
2 .27 1.53-1.04 2.2-.82 2.2-.82.44 1.1.16 1.92.08 2.12.51.56.82 1.27.82 2.15 0 3.07-1.87 3.75-3.65
3.95.29.25.54.73.54 1.48 0 1.07-.01 1.93-.01 2.2 0 .21.15.46.55.38A8.013 8.013 0 0 0 16 8c0-4.42-3.58-8-8-8z"></path></svg>""",
            "class": "",
        },
    ],
}

# Read the Markdown files in the same way as GitHub
myst_heading_anchors = 6
myst_fence_as_directive = ["mermaid"]

# The default is too small to read the diagrams
mermaid_height = "auto"

breathe_default_project = "ocre"
breathe_domain_by_extension = {"h": "c"}

# Only with OCRE_DOCS_INTERNAL: check internal.cmake
if not tags.has("internal"):  # noqa: F821
    exclude_patterns.append("Internal.rst")


def internal_headers(app):
    """The internal headers: the path of each one, its project of Breathe, and the names that it declares"""
    for project, xml in app.config.breathe_projects.items():
        if not project.startswith("internal"):
            continue
        # The name of the file with a header can be different, for example in upper case or in a directory
        index = ElementTree.parse(Path(xml) / "index.xml")
        for compound in index.iterfind("compound[@kind='file']"):
            header = ElementTree.parse(
                Path(xml) / f"{compound.get('refid')}.xml").find("compounddef")
            names = {n.text for n in header.iterfind("innerclass")}
            names |= {n.text for n in header.iterfind(".//memberdef/name")}
            yield header.find("location").get("file"), project, names


def add_internal(app, docname, source):
    """Add the page with the internal functions to the navigation, and everything that Doxygen has found to this page"""
    if not app.tags.has("internal"):
        return
    if docname == "index":
        source[0] += "   Internal\n"
    if docname != "Internal":
        return

    group = None
    known = set()
    for path, project, names in sorted(internal_headers(app)):
        directory = "/".join(path.split("/")[:2])
        if directory != group:
            group = directory
            source[0] += f"\n{group}\n{'-' * len(group)}\n"

        # Several systems or programs can have the same name, but Sphinx wants to know it only once. The first one can be
        # the target of a link, and the others are in a namespace, which the page does not show.
        namespace = re.sub(r"\W", "_", path) if names & known else "NULL"
        source[0] += (f"\n{path}\n{'~' * len(path)}\n\n.. c:namespace:: {namespace}\n\n"
                      f".. doxygenfile:: {Path(path).name}\n   :project: {project}\n")
        known |= names


def add_sdk_page(app, docname, source):
    """Take the pages of the Ocre SDK from there"""
    if docname in SDK_PAGES:
        source[0] = read_page(docname)
        # Sphinx does not read the file there, so it has to know when to make the page again
        app.env.note_dependency(SDK / SDK_PAGES[docname])


def allow_parts_of_files(app, doctree):
    """The pages of the samples show parts of their files, such as some arguments of a function. This alone is not valid
    code, which is a warning, so it is a text without colors."""
    if app.env.docname not in SDK_PAGES:
        return

    for block in doctree.findall(nodes.literal_block):
        language = block.get("language", "default")
        # Sphinx already does the same if there is no language
        if language == "default":
            continue
        try:
            lexer = get_lexer_by_name(language)
        except ClassNotFound:
            # Sphinx says it later, with the page and the line
            continue
        if any(token is Error for token, _ in lexer.get_tokens(block.astext())):
            block["language"] = "text"


def check_sample_pages(app):
    """Each sample has a page, and each page has a sample. The manual pages have none of them."""
    if not manual_names:
        for error in check_samples(DOCS, SDK, DOCS.parent / "src/samples"):
            logger.warning(error)


def navigation():
    """The groups of README.md: the level of the heading, its text, and the links to pages in this group"""
    readme = (DOCS / "README.md").read_text(encoding="utf-8")

    for level, section in re.findall(r"^(###?) (.*?)(?=^###? |\Z)", readme, flags=re.DOTALL | re.MULTILINE):
        # The text of a link is the name of the page there. It is shorter than the title if the group already says a part.
        pages = re.findall(r"\[([^\]]*)\]\((\w[^):]*)\.md\)", section)
        if pages:
            yield len(level), section.splitlines()[0], pages


def add_navigation(app, docname, source):
    """Make the navigation from the links of README.md, so there is only one list of pages.

    A page that is not in README.md is an error."""
    if docname != "index":
        return

    for _, caption, pages in navigation():
        source[0] += f"\n.. toctree::\n   :hidden:\n   :caption: {caption}\n\n"
        source[0] += "".join(f"   {name} <{page}>\n" for name, page in pages)


def add_moved_pages(app, exception):
    """Write a page at each old address, which opens the new one, with the same section"""
    if exception or app.builder.name != "html":
        return

    for old, new in MOVED_PAGES.items():
        root = "../" * old.count("/")
        path = Path(app.outdir) / f"{old}.html"
        if new not in app.env.found_docs:
            raise ValueError(f"MOVED_PAGES: there is no page '{new}'")
        if old in app.env.found_docs:
            raise ValueError(f"MOVED_PAGES: '{old}' is a page again")
        path.parent.mkdir(parents=True, exist_ok=True)
        sections = json.dumps(MOVED_SECTIONS.get(old, {}))
        path.write_text(f"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>This page has moved</title>
<link rel="canonical" href="{root}{new}.html">
<script>
const sections = {sections};
const section = location.hash.slice(1);
location.replace("{root}" + (Object.hasOwn(sections, section) ? sections[section] : "{new}.html" + location.hash));
</script>
<noscript><meta http-equiv="refresh" content="0; url={root}{new}.html"></noscript>
</head>
<body><p>This page has <a href="{root}{new}.html">moved</a>.</p></body>
</html>
""", encoding="utf-8")


def nest_navigation(app, pagename, templatename, context, doctree):
    """Put the groups with a small heading inside of the ones with a large heading.

    Sphinx makes a flat list, with one caption for each group. The small ones become an entry of the list before them,
    with their pages below it. The theme then adds what is necessary to open and close them."""
    if "toctree" not in context:
        return

    # The theme needs it, but the manual pages do not
    from bs4 import BeautifulSoup

    small = {caption for level, caption, _ in navigation() if level == 3}
    flat = context["toctree"]

    def nested(**options):
        soup = BeautifulSoup(flat(**options), "html.parser")
        for caption in soup.find_all("p", class_="caption"):
            text = caption.get_text()
            if text not in small:
                continue

            pages = caption.find_next_sibling("ul")
            group = soup.new_tag("li", attrs={"class": ["toctree-l1"]})
            if pages.find("li", class_="current"):
                group["class"].append("current")
            anchor = nodes.make_id(text)
            # In index itself, its address is only "#"
            index = context["pathto"]("index").rstrip("#")
            link = soup.new_tag("a", attrs={"class": "reference internal",
                                            "href": f"{index}#{anchor}"})
            link.string = text

            caption.find_previous_sibling("ul").append(group)
            group.extend([link, pages.extract()])
            for page in pages.find_all("li", class_="toctree-l1"):
                page["class"][page["class"].index("toctree-l1")] = "toctree-l2"
            caption.decompose()
        return str(soup)

    context["toctree"] = nested


def prepare_manual(app, docname, source):
    """Change a page into what a manual page needs"""
    if not manual_names:
        return

    # Sphinx makes the section NAME from the title. What comes before the first section is the description, but the page
    # of a program already has one, after its synopsis.
    title, introduction, sections = re.fullmatch(
        r"(.*?\n# [^\n]*\n)(.*?)(\n## .*)", manual_texts[docname], flags=re.DOTALL).groups()
    if "\n## Description\n" in sections:
        introduction = ""
    else:
        title += "\n## Description\n"
    source[0] = title + introduction + sections


class LinkToGitHub(SphinxTransform):
    """Link to GitHub for the files that are not pages, such as ../.github/CONTRIBUTING.md.

    In a manual page, the other pages are not there either. A link to one of them becomes the name of its manual page,
    such as "ocre-vfs-timer(7)", or a link to GitHub if it has none."""

    default_priority = 500

    def apply(self):
        self.link_to_github()
        if manual_names:
            self.link_to_manual()

    def link_to_manual(self):
        this = manual_names[self.env.docname]

        # In a table, an address would make the column too wide
        for node in list(self.document.findall(nodes.reference)):
            if node.get("refuri") and self.is_in_table(node):
                node.replace_self(node.children)

        for node in list(self.document.findall(addnodes.pending_xref)):
            if node.get("refdomain") != "doc":
                continue

            name = manual_names.get(node["reftarget"])
            anchor = node.get("reftargetid")
            if name and anchor and anchor not in manual_anchors[node["reftarget"]]:
                raise ValueError(f"{self.env.docname}.md has a link to {node['reftarget']}.md#{anchor}, which is not in "
                                 "this manual page")
            if name == this:
                # It is in this manual page
                node.replace_self(node.children)
            elif name and node.get("reftargetid") and self.is_in_table(node) and self.is_code(node):
                # A link to a section, such as the one of an option. The name would make the column too wide.
                node.replace_self(node.children)
            elif name and self.is_code(node):
                # The text is only the name of a program or of a driver
                node.replace_self(nodes.strong("", name))
            elif name:
                node.replace_self(
                    [*node.children, nodes.Text(" ("), nodes.strong("", name), nodes.Text(")")])
            elif self.is_in_table(node):
                node.replace_self(node.children)
            else:
                url = f"{GITHUB}/docs/{node['reftarget']}.md"
                if node.get("reftargetid"):
                    url += f"#{node['reftargetid']}"
                node.replace_self(nodes.reference(
                    "", "", *node.children, refuri=url))

    @staticmethod
    def is_code(node):
        """If the text of a link is only code, such as the name of a driver"""
        while len(node.children) == 1 and not isinstance(node, nodes.literal):
            node = node.children[0]
        return isinstance(node, nodes.literal)

    @staticmethod
    def is_in_table(node):
        while node.parent is not None:
            node = node.parent
            if isinstance(node, nodes.entry):
                return True
        return False

    def link_to_github(self):
        # MyST links to a page for any Markdown file, without the .md, and to a download for the others
        links = [(node, node["reftarget"] + ".md") for node in self.document.findall(addnodes.pending_xref)
                 if Path(node["reftarget"]).is_absolute()]
        links += [(node, self.env.relfn2path(node["reftarget"], node["refdoc"])[1])
                  for node in self.document.findall(addnodes.download_reference)]

        for node, path in links:
            url = f"{GITHUB}/{Path(path).relative_to(DOCS.parent).as_posix()}"
            anchor = node.get("reftargetid")
            if anchor:
                url += f"#{anchor}"
                if anchor not in heading_anchors(Path(path).read_text(encoding="utf-8")):
                    logger.warning(
                        "a link to a heading that does not exist: %s", url, location=node)
            link = nodes.reference("", "", *node[0].children, refuri=url)
            node.replace_self(link)


class ManualTranslator(ManualPageTranslator):
    """Make manual pages that fit in a terminal of 80 columns, without warnings of groff"""

    # The columns that a table can use: 80, without the margins, the indentation of a section and the frame
    WIDTH = 66

    def header(self):
        # Do not stretch the lines to the right margin, because this is not possible for a line with a long address.
        # The first one is for groff before 1.23, and the second one since then.
        return super().header().replace("\n", "\n.ad l\n.ds AD l\n", 1)

    def depart_table(self, node):
        """Give each column the width that it needs. Docutils gives the same one to all of them, which is too little
        for a long text, and too much for a "Yes"."""
        self.ensure_eol()
        rows = self._active_table._rows
        self._active_table = None

        def words(cell):
            # Without the requests and the escapes of groff, which do not use any space
            text = " ".join(line for line in cell if not line.startswith("."))
            text = re.sub(r"\\f\[?\w+\]?|\\&|\\%|\\:", "", text)
            return re.sub(r"\\\(..|\\.", "x", text).split()

        count = max(len(row) for row in rows)
        smallest = [1] * count
        largest = [1] * count
        for row in rows:
            for i, cell in enumerate(row):
                smallest[i] = max([smallest[i], *map(len, words(cell))])
                largest[i] = max(largest[i], len(" ".join(words(cell))))

        # A table in a list has less room
        depth = 0
        parent = node.parent
        while parent is not None:
            depth += isinstance(parent, nodes.list_item)
            parent = parent.parent
        room = self.WIDTH - 4 * depth - 3 * (count - 1)
        widths = largest
        if sum(largest) > room:
            # The longest word of each column must fit. The columns with long texts share the rest.
            spare = max(room - sum(smallest), 0)
            wanted = [large - small for small, large in zip(smallest, largest)]
            total = max(sum(wanted), 1)
            widths = [small + spare * want // total
                      for small, want in zip(smallest, wanted)]

        columns = "|".join(f"lw({width}n)" for width in widths)
        self.body += [".TS\n", "box;\n", f"{columns}.\n"]
        for number, row in enumerate(rows):
            if number:
                self.body.append("_\n")
            cells = []
            for cell in row:
                while cell and cell[0] in ("\n", ".sp\n"):
                    del cell[0]
                while cell and cell[-1] in ("\n", ".sp\n"):
                    del cell[-1]
                text = "".join(cell).rstrip("\n")
                cells.append(f"T{{\n{text}\nT}}")
            self.body.append("\t".join(cells) + "\n")
        self.body.append(".TE\n")


def setup(app):
    # Before the navigation, because this adds an entry to the last list of index.rst
    app.connect("source-read", add_internal, priority=400)
    app.connect("source-read", add_sdk_page)
    app.connect("doctree-read", allow_parts_of_files)
    app.connect("builder-inited", check_sample_pages)
    app.connect("source-read", add_navigation)
    # The theme uses the priority 500, and must see the result
    app.connect("html-page-context", nest_navigation, priority=400)
    app.connect("source-read", prepare_manual)
    app.connect("build-finished", add_moved_pages)
    app.add_transform(LinkToGitHub)
    app.set_translator("man", ManualTranslator)
