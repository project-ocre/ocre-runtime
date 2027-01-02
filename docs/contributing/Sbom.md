<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# SBOM and licenses

An SBOM (software bill of materials) is the list of everything that is in a program: which files, from which projects and versions, and with which licenses. Use it to find out if a security problem of another project affects you, and what you have to do to distribute Ocre with your product.

This page is for those who distribute Ocre with a product, and for those who add code or a library to Ocre.

There is one for each package for Linux, except for `ocre-keys`, which has no program, and for the [firmware](../building/samples/firmware.md) sample on each real board, with NuttX and with Zephyr. They are JSON files in the format [SPDX](https://spdx.dev) 2.3, which many tools can read. CI creates them for each change, next to the [packages and the firmware](GithubWorkflows.md#results), and fails if there is a license that is not accepted.

Run the commands of this page from the root of the repository.

## What is in it

| Name | What it is |
|------|------------|
| `SPDXRef-Package-...` | The package or the firmware, with the checksum of its file |
| `SPDXRef-Program-...` | Each program. `GENERATED_FROM` has its source files, `STATIC_LINK` and `DYNAMIC_LINK` its libraries |
| `SPDXRef-Component-...` | The projects that the source files come from, with the commit: Ocre, the runtime engine, NuttX, Zephyr and others |
| `SPDXRef-Library-...` | What does not come from source code: shared libraries, and parts of the compiler and of the C library |
| `SPDXRef-File-...` | Each source file and header, with its checksum and license |

It only has what was compiled for the program, and the headers for that. For example, the runtime engine has many files that Ocre does not use. They are not in the list. But one function is enough to have the complete file in it.

These are not in the list:

- The shared libraries, such as libcurl, are named, but without a version. It is the one of your system.
- Headers of the compiler, the C library and the shared libraries.
- The containers, which are not a part of Ocre. If you add images to the firmware for Zephyr on the `b_u585i_iot02a` or the `esp32s3_devkitc`, their files in the working directory are there, but not what is in them. In the firmware for NuttX, all the images are in one generated file, `images.c`, so only this file is there.

## Create it for Linux

The [packages](../using/Packages.md#build-the-packages) already have one. For your own build, this needs Python 3.12 or newer, and the option `OCRE_SBOM`:

```sh
cmake -B build -DOCRE_SBOM=ON
cmake --build build --target sbom
```

This writes `ocre-client.spdx.json`, `ocre-server.spdx.json` and `ocre-daemonless.spdx.json` in `build/sbom`, and checks the licenses. With the option, the programs have debug information, which has the names of the source files. Remove it with `strip`. The code is the same.

For other programs in the same build, such as your own application, use `scripts/sbom/linux.py` directly. Its option `--help` shows how.

## Create it for a firmware with NuttX

This works for the build directory of `build.sh`, which is `build` here:

```sh
src/samples/firmware/nuttx/build.sh esp32s3-devkit
scripts/sbom/nuttx.py --build build --name ocre-nuttx-esp32s3-devkit --output sbom.spdx.json
scripts/sbom/check.py sbom.spdx.json
```

The script reads the map that the linker writes, and the files `Make.dep` of NuttX. It does not need debug information, which would make the firmware for the ESP32-S3 larger.

The SSH server needs the crypto of NuttX, which also has DES. Its license wants an acknowledgement in all advertising of the product, so `ssh.conf` leaves it out with `CONFIG_CRYPTO_SW_DES`. If your program needs DES, the check fails.

The firmware for the ESP32-S3 has two versions of Mbed TLS: `nuttx-mbedtls` for the downloads with https and the signatures of the images, and `esp-mbedtls`, a fork of Espressif for Wi-Fi. The cryptography of the second one is another project, `esp-tf-psa-crypto`. If there is a security problem in Mbed TLS or TF-PSA-Crypto, check all of them.

## Create it for a firmware with Zephyr

This uses [`west spdx`](https://docs.zephyrproject.org/latest/develop/west/zephyr-cmds.html#software-bill-of-materials-west-spdx) of Zephyr, so it does not work for `native_sim`. It needs the west workspace of [Building for Zephyr](../building/Zephyr.md). The build needs an option of Zephyr:

```sh
west build -p always -b pico_plus2/rp2350b/m33_0/w src/samples/firmware/zephyr -- -DCONFIG_BUILD_OUTPUT_META=y
scripts/sbom/zephyr.py --build build --output sbom.spdx.json
scripts/sbom/check.py sbom.spdx.json
```

`west spdx` writes four documents, which only know Ocre as one module, and have no headers and no libraries of the compiler. The script puts everything in one document. The original ones are in `build/spdx`.

## The licenses for the users of a firmware

Most licenses want that whoever gets the program also gets their text, and the copyrights of the files. If you give a firmware to others, for example in a product, create one file with everything from its SBOM, and add it:

```sh
scripts/sbom/notices.py --output LICENSES.txt sbom.spdx.json
```

It has the text of each license, with the copyrights of each project that uses it, and the `NOTICE` files that the Apache License asks for. If a file has a choice of licenses, it uses the first one that is [accepted](#the-accepted-licenses). It fails if the text of a license is missing, so there is never an incomplete file.

This is only for a firmware. The archives with the firmware of a [release](Release.md#the-files) already have the file. The packages for Linux and the [OCI image with Ocre](../using/OciImage.md) have their licenses in `/usr/share/doc/ocre-*/copyright`, which [the build](#add-code-from-another-project) creates.

The images that you add to the firmware are not in the file.

## The accepted licenses

Everything that we know about licenses is in `scripts/sbom/licenses.conf`:

| Section | Content |
|---------|---------|
| `[accepted]` | The accepted licenses, and why |
| `[component NAME]` | Other projects in the repository, or that the build downloads. The modules of Zephyr are not necessary here. `tag` tells how the tags of the project are named, such as `v{version}`, because tools use it to look for known security problems |
| `[library NAME]` | Shared libraries, and parts of the compiler |
| `[file PATH]` | The license of files that have no line with `SPDX-License-Identifier`, and how we know it. If the line is wrong, `instead_of` has what it says. If the script does not find the copyright of the file, it is in `copyright` |
| `[exception PATH]` | Files with a license that is only accepted for them, and why |

The texts of the licenses are in `scripts/sbom/texts`, with the name that SPDX has for them. If SPDX does not know the license, its name starts with `LicenseRef-`, and its text is also in the SBOM. If this text is in a file of Ocre, of the other project or of the compiler, do not copy it: the section has `text` with the path, which starts in the root of Ocre or in any directory above the file.

The accepted licenses are permissive, so Ocre can be a part of a product that is not open source. But most of them want their text in the documentation of the product.

## If the check fails

`the license is not known`: the file has no line with `SPDX-License-Identifier`. Read the file, and the license of its project. Add a section `[file ...]` with the license, and write in `reason` where you found it. Never guess it. If you cannot find it, nobody is allowed to use the file.

`... is not accepted`: do not use this code, or ask in the pull request. The maintainers decide if it goes to `[accepted]` or, only for these files, to an `[exception ...]`. In both cases, also add its text.

`There is no text of ...`: add the text of the license to `scripts/sbom/texts`. For the ones of SPDX, take it from [its list](https://github.com/spdx/license-list-data/tree/main/text), without the line for the copyright, because this comes from the files.

`does not belong to any component` and `is not in licenses.conf`: there is a new project or library. Add its section. The check knows that a file is from another project if the build has downloaded it, or if there is a `LICENSE` or `COPYING` file in its directory or in one above it.

## Add code from another project

1. Look for its license, and check that it is accepted.
2. Do not remove its copyright and license.
3. Put it in its own directory with its `LICENSE` file, or add it as a submodule.
4. Add a `[component ...]` to `licenses.conf`. If the code is in the programs for Linux, also add the license with `ocre_add_license()` in `cmake/install.cmake`, because it has to be in the packages. `ocre-client` only has a small part of the code, so the file says there which licenses are for it.
5. Create the SBOM.

If you update code that was copied to the repository, also change its `version` in `licenses.conf`, and check that the tag still has the form of `tag`.

## Tests

This tests the scripts with a very small program. It needs a compiler, and takes a few seconds:

```sh
python3 tests/sbom/test_sbom.py
```

To check that a document is valid, use the [tools of SPDX](https://github.com/spdx/tools-python). They print nothing if it is:

```sh
pip install spdx-tools
pyspdxtools -i sbom.spdx.json
```
