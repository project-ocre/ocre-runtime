<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Render the documentation

You can read the files of `docs` in GitHub, or render them as a website with [Sphinx](https://www.sphinx-doc.org). The website also has a search, and the API reference, which is made from the comments in the public headers.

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

## Change the documentation

- Add a link to each new page in `docs/README.md`. The navigation of the website is made from these links, and the build fails if a page is not there.
- Only use Markdown that GitHub also understands.
- Use relative links. If the file is not in `docs`, the link of the website goes to the `main` branch in GitHub. Links to directories do not work.
- For a new public header, add it to `docs/CMakeLists.txt` and `docs/Api.rst`.
