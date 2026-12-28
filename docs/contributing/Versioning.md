<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Versioning

This page explains where the version of Ocre comes from, and how a program can read it. It is for anyone who builds or releases Ocre, and for anyone who uses the Ocre Library.

The [`ocre version`](../using/cli/ocre.md#ocre-version) command prints these values.

## Source components

The version that is compiled into Ocre has several parts.

The file `src/common/version.h` has the version string of the Ocre Library, and the file `commit_id.h` has its commit ID. The build makes `commit_id.h` in the build directory, except if the file is already in `src/common`. Without this file and without a git repository, the build fails.

These are not related to the version of NuttX or Zephyr, or to the version of your application, such as the `VERSION` file in the directory of a Zephyr application.

## Version variables

These files together form the Ocre version variables, which are compiled statically into the `struct ocre_config ocre_build_configuration` struct defined in `ocre/common.h`:

```c
struct ocre_config {
	const char *version;	/**< Version of the Ocre Library */
	const char *commit_id;	/**< Commit ID of the build tree */
	const char *build_info; /**< Host build information */
	const char *build_date; /**< Build date */
};

extern const struct ocre_config ocre_build_configuration;
```

The specific meaning of these variables is as follows:

### version

The version of the Ocre Library. It has the form Major.Minor.Patch, and is defined in the `version.h` file.

It follows the semantic versioning format.

Note the `version.h` file is not generated automatically. Instead it is changed by hand for each [release](Release.md).

### commit_id

The commit ID of the source tree.

The format is `commit-hash[-dirty]`. The build system makes it with `git describe --always --abbrev=0 --exclude='*' --dirty`. So it is the hash of the current commit, with `-dirty` at the end if the working tree has changes that are not committed.

If `src/common/commit_id.h` exists, the build uses it. This is the case for the source code of a release, also if it is inside of another git repository. Otherwise, each build writes the commit to `include/commit_id.h` in the build directory. If the source tree is also not a git repository, the build fails.

In a build for NuttX, it is the complete hash, without `-dirty`. If the build downloaded the sources, it is the value of `CONFIG_SYSTEM_OCRE_VERSION`.

This file should never be created or modified by the user. The archive with the source code of a [release](Release.md#the-files) already has it, because it is not a git repository.

### build_info

Information about the computer of the build. Each build writes it.

It has the format `user @ system`, where `user` is the value of the `USER` environment variable, and `system` is the output of `uname -a`. In a build for NuttX, it is only `NuttX`.

### build_date

The date of the build. Each build writes it.

It has the format `YYYY-MM-DD HH:MM:SS TZ`, and is made by `date +'%Y-%m-%d %H:%M:%S %Z'`. In a build for NuttX, it is always in UTC.

For more information about the build system, see [Linux build system](BuildSystemLinux.md), [NuttX build system](BuildSystemNuttx.md) and [Zephyr build system](BuildSystemZephyr.md).
