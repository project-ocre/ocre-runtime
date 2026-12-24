# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Configuration of Sphinx. Use it with the CMakeLists.txt of this directory.

import re
from pathlib import Path

from docutils import nodes
from sphinx import addnodes
from sphinx.transforms import SphinxTransform

DOCS = Path(__file__).resolve().parent
GITHUB = "https://github.com/project-ocre/ocre-runtime/blob/main"

project = "Ocre"
author = "contributors to Project Ocre"
copyright = author

extensions = ["breathe", "myst_parser", "sphinxcontrib.mermaid"]

# README.md is included by index.rst
exclude_patterns = ["README.md"]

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


class LinkToGitHub(SphinxTransform):
    """Link to GitHub for the files that are not pages, such as ../.github/CONTRIBUTING.md"""

    default_priority = 500

    def apply(self):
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


def setup(app):
    app.connect("source-read", add_navigation)
    app.add_transform(LinkToGitHub)
