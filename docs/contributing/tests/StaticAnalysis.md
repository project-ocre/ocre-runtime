<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# Static analysis

This page is for everybody who changes the C code of Ocre. It shows how to run the static analysis, and what to do with its messages.

The static analysis looks for bugs in the C code without running it. It finds errors in paths that the tests do not execute, for example when there is no more memory. It uses two tools, because each one finds bugs that the other does not:

- [cppcheck](https://cppcheck.sourceforge.io/)
- [clang-tidy](https://clang.llvm.org/extra/clang-tidy/), with the [Clang static analyzer](https://clang.llvm.org/docs/ClangStaticAnalyzer.html) and the warnings of the compiler

## Run

Get the submodules first, and run this from the root of the repository. It takes less than a minute:

```sh
sh scripts/check_static_analysis.sh
```

CI runs the same script. It fails if there is any message, if a tool is missing, or if cppcheck has stopped before the end of a file, for example because of an `#error` in a header.

The script configures the build in `build/static-analysis`, but only compiles one small library, which has the generated headers. The tools use the same options as the compiler. If the script fails, everything that the tools have printed is also there: in `cppcheck.log`, `clang-tidy.log` and `clang-tidy.err`. `cppcheck.err` also has the messages about code that is not ours.

The results depend on the version of the tools. The ones of Ubuntu 24.04, in the [Devcontainer for Linux](../../building/Devcontainers.md), are the reference.

## What is checked

All the files in `src` that are a part of the Linux build: the Ocre Library, the shell, the programs and the samples.

These are not checked:

- Code that is not ours: the runtime engine, `uthash`, `core_json`, `miniz` and `p256-m`. But the macros of `uthash` are checked where we use them.
- The code for NuttX in `src/platform/nuttx` and `src/programs/nuttx`
- The code for Zephyr in `src/platform/zephyr` and `src/programs/zephyr`
- Other files that are only built for these two
- The tests

The checks of clang-tidy are in `.clang-tidy`, which many editors also use. The ones of cppcheck are in the script.

## If there is a message

First, assume that it is right. clang-tidy shows each step that leads to the problem.

If it is a false alarm, try to make the code clearer. For example, if the tool believes that a pointer can be `NULL`, a reader could believe it too.

If this makes no sense, disable the message in the line before, and write the reason:

```c
/* cppcheck-suppress doubleFree ; if fdopen() fails, it does not close the file descriptor */
close(copy);
```

For clang-tidy, always write the name of the check:

```c
/* NOLINTNEXTLINE(clang-analyzer-unix.Malloc): the list owns it now */
```

If a `cppcheck-suppress` is not needed anymore, cppcheck reports it as `unmatchedSuppression`. clang-tidy cannot do this for `NOLINTNEXTLINE`, so check the old ones when you change the code around them.

## What it does not find

No message does not mean that there is no bug. For example, neither tool notices a mutex that stays locked after an error. The [sanitizers](README.md#sanitizers) find other types of errors, while the tests run.
