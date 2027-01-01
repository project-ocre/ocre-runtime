<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Render the documentation

The Markdown files of `docs` are the source of the documentation. Only the page of [`ocre-image`](../using/cli/ocre-image.md) and the ones of the [container samples](../containers/samples/README.md#container-samples) come from the [Ocre SDK](https://github.com/project-ocre/ocre-sdk), where the programs are. Check [Pages of the Ocre SDK](#pages-of-the-ocre-sdk). There are three ways to read them:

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

Then build it, from the root of the repository. The first command gets the Ocre SDK:

```sh
git submodule update --init ocre-sdk
cmake -S docs -B build/docs
make -C build/docs docs
```

Open `build/docs/html/index.html` in a browser. The diagrams need access to the internet, because the page loads [Mermaid](https://mermaid.js.org) from there.

Every warning is an error. For example, the build fails if a link goes to a page or a heading that does not exist, also in a file outside of `docs`. It does not check the links to other websites.

CI does the same for each pull request. The website is in the `ocre-docs` artifact, in the page of the run.

## Internal functions

The [API reference](../Api.rst) only has the public headers. If you change Ocre itself, you can also have the functions, types and macros that its files share:

```sh
cmake -S docs -B build/docs -DOCRE_DOCS_INTERNAL=ON
make -C build/docs docs
```

Open `build/docs/html-internal/Internal.html`. The rest of the documentation is there too. The option is off by default, and the website never has this page, because everything in it can change at any time.

The page has all the headers in `src` that are not public, in groups by directory. A new header is there by itself. `docs/internal.cmake` has the exceptions, which are the code of other projects.

A function, a type, a macro or a variable without a comment is an error, and CI checks this for each pull request. Doxygen cannot see all of them, so check these yourself: the values of an `enum`, the members of a structure, and a structure that is only declared. They need a comment if the name is not enough. It also does not see what is only there with an option, such as `#ifdef CONFIG_OCRE_VFS`. Add a new option to `DOXYGEN_PREDEFINED` in `docs/internal.cmake`.

To write a comment:

- Begin it with `/**`. A text about the complete header begins with `@file`, without the name of the file.
- One sentence is enough if the name is clear. Do not only repeat the name.
- Use `@param` and `@return` for what the caller has to know: who frees the memory, if it can be `NULL`, what a negative value means, or which lock is needed.
- If each system has its own version of a header, as in `src/platform`, each one has its own comments. They are all in the page.
- Put a path such as `<workdir>/images` and an option such as `--porcelain` in backticks. Otherwise, Doxygen changes them.

## Manual pages

The [packages for Linux](../using/Packages.md) have manual pages, such as `man ocre` and `man ocre-vfs-timer`. They are made from the same files, so nobody writes them twice. This only needs the Python packages from above:

```sh
docs/build_man.sh build/man
man build/man/client/ocre.1
```

There is one directory for each package, because `ocre-client` and `ocre-daemonless` have different pages with the same name. The directory `sdk` has the page of `ocre-image`, which is not in the packages. [Text for some readers](#text-for-some-readers) explains how this is written.

| Manual page | Made from |
|-------------|-----------|
| `ocre(1)` | `docs/using/cli/ocre.md` |
| `ocred(8)` | `docs/using/cli/ocred.md` |
| `ocre-image(1)` | `docs/ocre-image.md` of the Ocre SDK |
| `ocre-vfs(7)` | `docs/using/vfs/README.md` |
| `ocre-vfs-mounting(7)` | `docs/using/vfs/Mounting.md` |
| `ocre-vfs-timer(7)`, and so on | The page of each driver that works on Linux, according to the tables of `docs/using/vfs/README.md` |

`docs/conf.py` has the list, and the rules:

- The title of the page is not used. The name and the short description of a manual page are in `docs/conf.py`.
- What is only for other readers is not there. If a page then still names NuttX, Zephyr or one of their options, the build fails.
- In the pages of `docs/using/cli`, the sections have the usual names of a manual page: Synopsis, Description, Options, Environment, Files, See also.
- A link to another of these pages becomes the name of its manual page, such as `ocre-vfs-timer(7)`. A link to any other page becomes its address in GitHub.

`packages/build.sh` does this by itself. CI also builds the pages for each pull request, and the [package tests](tests/PackageTests.md) check that `man` shows them without warnings.

## Pages of the Ocre SDK

The text of these pages is only in the Ocre SDK, next to the program that it describes. The website takes it from the submodule `ocre-sdk`, so it always fits the version that is there. To change such a page, change it in the Ocre SDK, and then update the submodule.

In `docs`, there is a file with the same name, which only has a link for the readers on GitHub. So do not link to one of its sections from another page: on GitHub, they are not there.

| File in `docs` | Made from, in the Ocre SDK |
|----------------|----------------------------|
| `using/cli/ocre-image.md` | `docs/ocre-image.md` |
| `containers/samples/NAME.md` | `samples/NAME/README.md` |

`docs/sdk.py` changes the links, so that each page is right in both places:

| Link in the Ocre SDK | On the website |
|----------------------|----------------|
| The address of a page of Ocre, `https://github.com/project-ocre/ocre-runtime/blob/main/docs/...` | This page of the website |
| A relative link to a file that is also a page here, such as `../blink/README.md` | This page of the website |
| A relative link to another file, such as `main.c` or `../../README.md#sockets` | The file in GitHub, in the `main` branch of the Ocre SDK |
| A relative link to a picture, as in `![The page](page.png)` | The picture is a part of the website |

Only links and pictures of the form `[text](file)` and `![text](file)` work. The build fails if the file or the heading does not exist, if a link goes to a directory, or if a link or a picture has another form, such as HTML or `[text]: file`. Code has to be between two lines with ` ``` `.

### Samples

Each sample needs a page, and a row in the [overview](../containers/samples/README.md). The build of the website fails if a page or a row is missing, if there is one without a sample, or if the images in the row are not the ones of the sample.

- **A new container sample:** add it to the Ocre SDK, with its `README.md`, and update the submodule. Then copy one of the files in `docs/containers/samples`, and change the name in it.
- **A new sample in `src/samples`:** write its page in `docs/building/samples`, with the name of its directory.

For both, add the row to the overview, and a link to `docs/README.md`.

`python3 tests/docs/test_sdk.py` tests all of this.

## Text for some readers

The pages for users are for Linux, NuttX and Zephyr, but a manual page is only for one [mode](../using/Packages.md#daemon-or-daemonless) on Linux. So a comment says for whom a text is. GitHub and the website show all of it, and do not show the comment. So the text itself must also say it, such as "Only daemonless".

| Name | Who reads it |
|------|--------------|
| `daemon` | The manual pages of the packages with the daemon, `ocre-client` and `ocre-server` |
| `daemonless` | The manual pages of the package without a daemon, `ocre-daemonless` |
| `nuttx`, `zephyr` | Nobody on Linux |
| `website` | Nobody on Linux. For what only makes sense if all the systems are together |

There can be several names, such as `<!-- only: daemon, daemonless -->`. A text without a comment is for everybody. This is how to write it:

````markdown
<!-- only: nuttx, zephyr -->

Some paragraphs, a list or a complete section.

<!-- end -->

- One line, such as an entry of a list <!-- only: daemon -->

| Option | Linux | Zephyr <!-- only: zephyr --> |
|--------|-------|--------|
| `-a` | One row | Yes |
| `-b` | Not on Linux | Yes <!-- only: zephyr --> |

This works on Linux<!-- only: nuttx --> and NuttX<!-- end -->.
````

In the first row of a table, the comment is for the column. In the other rows, it is at the end of the last cell, and for this row.

The build of the manual pages fails if a name does not exist, if a comment looks like one of these but is not, such as `<!-- only daemon -->`, if an end is missing, if one comment is inside of another one, or if a link goes to a section that is not in the same manual page anymore. `docs/guards.py` has the rules, and `python3 tests/docs/test_guards.py` tests them. The [end-to-end tests](tests/EndToEndTests.md#add-a-case) use it too, to know which commands and options each target has.

## Change the documentation

- If you move or remove a page, add its old address to `MOVED_PAGES` in `docs/conf.py`, and the sections that have another name now to `MOVED_SECTIONS`. Then links of other websites still work.
- Put a new page in the directory of its readers, and add a link to it in the same group of `docs/README.md`: `using` for users, `containers` for anyone who develops containers, `building` for integrators, `how-it-works`, and `contributing`. The navigation of the website is made from these links and their headings: a `##` is a group, and a `###` a smaller one inside of it, which can be opened and closed. The build fails if a page is not there. Link to each page only once, except for links to one of its sections.
- The text of the link in `docs/README.md` is the name of the page in the navigation. It does not repeat its group: `timer`, and not "Driver timer". The title of the page is the same, except if it would not be clear alone, for example in a search result: the page "Pico Plus 2 W with NuttX" is only "Pico Plus 2 W" in the group "NuttX boards".
- Only use Markdown that GitHub also understands.
- Use relative links. If the file is not in `docs`, the link of the website goes to the `main` branch in GitHub. Links to directories do not work.
- For a new public header, add it to `docs/CMakeLists.txt` and `docs/Api.rst`. There is nothing to add for an [internal one](#internal-functions).
- A new driver of virtual files gets its manual page by itself, if its row in the table "Differences between the systems" of `docs/using/vfs/README.md` has "Yes" for Linux. Add its name to `MANUALS` in `tests/packages/test_packages.py`.
- Never write a manual page by hand. Change the Markdown file.
