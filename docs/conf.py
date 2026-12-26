# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Configuration of Sphinx. Use it with the CMakeLists.txt of this directory, for the website, or with build_man.sh, for
# the manual pages.

import re
from pathlib import Path

from docutils import nodes
from sphinx import addnodes
from sphinx.transforms import SphinxTransform
from sphinx.writers.manpage import ManualPageTranslator

DOCS = Path(__file__).resolve().parent
GITHUB = "https://github.com/project-ocre/ocre-runtime/blob/main"

project = "Ocre"
author = "contributors to Project Ocre"
copyright = author
version = release = re.search(r'OCRE_VERSION_STRING "(.*)"',
                              (DOCS.parent / "src/common/version.h").read_text(encoding="utf-8"))[1]

extensions = ["breathe", "myst_parser", "sphinxcontrib.mermaid"]

# README.md is included by index.rst
exclude_patterns = ["README.md"]

# The manual pages of a package for Linux, with "-t man", and "-t daemon" or "-t daemonless". They are the page of each
# program, with all the commands in it, and the pages of the virtual files, with the drivers that work on Linux.
# manual_names has the name of the manual page of each of these pages, such as "ocre-vfs-timer(7)".
manual_names = {}

if tags.has("man"):  # noqa: F821, Sphinx defines it
    package = "daemon" if tags.has("daemon") else "daemonless"  # noqa: F821
    how = "with the Ocre daemon" if package == "daemon" else "without a daemon"
    man_pages = [(f"cli/{package}", "ocre",
                  f"run WebAssembly containers, {how}", "", 1)]
    if package == "daemon":
        man_pages.append(("cli/ocred", "ocred", "the Ocre daemon", "", 8))
    man_pages += [
        ("vfs/README", "ocre-vfs", "virtual files for the containers of Ocre", "", 7),
        ("vfs/Mounting", "ocre-vfs-mounting",
         "how to give virtual files to a container of Ocre", "", 7),
    ]

    # The table of the drivers says which ones work on Linux
    for driver, systems in re.findall(r"^\| \[`(\w+)`\]\(drivers/\w+\.md\) *\|[^|]*\|([^|]*)\|",
                                      (DOCS / "vfs/README.md").read_text(encoding="utf-8"), re.MULTILINE):
        if "Linux" in systems:
            man_pages.append((f"vfs/drivers/{driver}", f"ocre-vfs-{driver}",
                              f"the driver {driver} for the virtual files of Ocre", "", 7))

    manual_names = {
        page: f"{name}({section})" for page, name, _, _, section in man_pages}
    manual_names["cli/commands"] = "ocre(1)"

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
}

# Read the Markdown files in the same way as GitHub
myst_heading_anchors = 6
myst_fence_as_directive = ["mermaid"]

# The default is too small to read the diagrams
mermaid_height = "auto"

breathe_default_project = "ocre"
breathe_domain_by_extension = {"h": "c"}


def add_navigation(app, docname, source):
    """Make the navigation from the links of README.md, so there is only one list of pages.

    A page that is not in README.md is an error."""
    if docname != "index":
        return

    readme = (DOCS / "README.md").read_text(encoding="utf-8")

    for section in readme.split("\n## ")[1:]:
        caption = section.splitlines()[0]
        pages = re.findall(r"\]\((\w[^):]*)\.md\)", section)
        if not pages:
            continue
        source[0] += f"\n.. toctree::\n   :hidden:\n   :caption: {caption}\n\n"
        source[0] += "".join(f"   {page}\n" for page in pages)


def prepare_manual(app, docname, source):
    """Change a page into what a manual page needs"""
    if not manual_names:
        return

    # Sphinx makes the section NAME from the title. What comes before the first section is the description, but the page
    # of a program already has one, after its synopsis.
    title, introduction, sections = re.fullmatch(
        r"(.*?\n# [^\n]*\n)(.*?)(\n## .*)", source[0], flags=re.DOTALL).groups()
    if docname != root_doc:
        source[0] = f"{title}\n## Description\n{introduction}{sections}"
        return

    # Replace the link to the commands with the commands themselves
    commands = (DOCS / "cli/commands.md").read_text(encoding="utf-8")
    commands = commands[commands.index("\n## "):].rstrip()
    sections, count = re.subn(r"\n## Commands\n.*?(?=\n## )", lambda match: commands + "\n", sections, count=1,
                              flags=re.DOTALL)
    if not count:
        raise ValueError(f"{docname} has no section 'Commands'")
    source[0] = title + sections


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
            text = node.children
            while len(text) == 1 and type(text[0]) is nodes.inline:
                text = text[0].children
            if name == this:
                # It is in this manual page
                node.replace_self(node.children)
            elif name and len(text) == 1 and isinstance(text[0], nodes.literal):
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
            if node.get("reftargetid"):
                url += f"#{node['reftargetid']}"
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
    app.connect("source-read", add_navigation)
    app.connect("source-read", prepare_manual)
    app.add_transform(LinkToGitHub)
    app.set_translator("man", ManualTranslator)
