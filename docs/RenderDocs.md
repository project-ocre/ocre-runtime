<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Render the documentation

The Markdown files of `docs` are the only source of the documentation. There are three ways to read them:

| | What it has | How it is made |
|---|---|---|
| GitHub | The files as they are | Nothing to do |
| Website | Also a search, and the API reference from the comments in the public headers | [Build](#build), with [Sphinx](https://www.sphinx-doc.org) and Doxygen |
| Manual pages | The command line and the virtual files, for `man` on Linux | [Manual pages](#manual-pages), with Sphinx |

## Build

This needs CMake, Doxygen, and Python 3.12 or newer. They are not all in the Devcontainers. On Ubuntu 24.04:

```sh
sudo apt install cmake make doxygen python3-venv
```

The versions of the Python packages are fixed in `docs/requirements.txt`. Install them in a virtual environment, out of the repository:

```sh
python3 -m venv ~/ocre-docs-venv
. ~/ocre-docs-venv/bin/activate
pip install -r docs/requirements.txt
```

Then build it, from the root of the repository:

```sh
cmake -S docs -B build/docs
make -C build/docs docs
```

Open `build/docs/html/index.html` in a browser. The diagrams need access to the internet, because the page loads [Mermaid](https://mermaid.js.org) from there.

Every warning is an error. For example, the build fails if a link goes to a page or a heading that does not exist. It does not check the links to other websites.

CI does the same for each pull request. The website is in the `ocre-docs` artifact, in the page of the run.

## Manual pages

The [packages for Linux](Packages.md) have manual pages, such as `man ocre` and `man ocre-vfs-timer`. They are made from the same files, so nobody writes them twice. This only needs the Python packages from above:

```sh
docs/build_man.sh build/man
man build/man/daemon/ocre.1
```

There is one directory for each package, because the page of the `ocre` command is different.

| Manual page | Made from |
|-------------|-----------|
| `ocre(1)` | `docs/cli/daemon.md` or `docs/cli/daemonless.md`, with all of `docs/cli/commands.md` in the place of its section "Commands" |
| `ocred(8)` | `docs/cli/ocred.md` |
| `ocre-vfs(7)` | `docs/vfs/README.md` |
| `ocre-vfs-mounting(7)` | `docs/vfs/Mounting.md` |
| `ocre-vfs-timer(7)`, and so on | The page of each driver that works on Linux, according to the tables of `docs/vfs/README.md` |

`docs/conf.py` has the list, and the rules:

- The title of the page is not used. The name and the short description of a manual page are in `docs/conf.py`.
- In the pages of `docs/cli`, the sections have the usual names of a manual page: Synopsis, Description, Options, Environment, Files, See also.
- A link to another of these pages becomes the name of its manual page, such as `ocre-vfs-timer(7)`. A link to any other page becomes its address in GitHub.

`packages/build.sh` does this by itself. CI also builds the pages for each pull request, and the [package tests](tests/PackageTests.md) check that `man` shows them without warnings.

## Change the documentation

- Add a link to each new page in `docs/README.md`. The navigation of the website is made from these links, and the build fails if a page is not there.
- Only use Markdown that GitHub also understands.
- Use relative links. If the file is not in `docs`, the link of the website goes to the `main` branch in GitHub. Links to directories do not work.
- For a new public header, add it to `docs/CMakeLists.txt` and `docs/Api.rst`.
- A new driver of virtual files gets its manual page by itself, if its row in the table of `docs/vfs/README.md` has Linux in the column "Works on". Add its name to `MANUALS` in `tests/packages/test_packages.py`.
- Never write a manual page by hand. Change the Markdown file.
