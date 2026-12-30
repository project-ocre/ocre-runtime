#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Looks for bugs in the C code of the Linux programs and samples, without running it
# Uses cppcheck and clang-tidy, with the same options as the build. The checks of clang-tidy are in .clang-tidy
# Needs the submodules

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
BUILD_DIR="$ROOT_DIR/build/static-analysis"
DATABASE_DIR="$BUILD_DIR/database"

for tool in cmake jq cppcheck clang-tidy run-clang-tidy; do
    if ! command -v "$tool" > /dev/null; then
        echo "ERROR: $tool was not found"
        exit 1
    fi
done

cd "$ROOT_DIR"

echo "Configuring the build."

cmake --log-level=WARNING -S . -B "$BUILD_DIR"

# Only this library has generated headers
cmake --build "$BUILD_DIR" --target OcreCommon > "$BUILD_DIR/headers.log" || {
    cat "$BUILD_DIR/headers.log"
    exit 1
}

# Only our code. The rest of the files are the runtime engine, and what the build generates.
mkdir -p "$DATABASE_DIR"
jq --arg src "$ROOT_DIR/src/" 'map(select(.file | startswith($src) and (startswith($src + "miniz/") | not)))' \
    "$BUILD_DIR/compile_commands.json" > "$DATABASE_DIR/compile_commands.json"

FILE_COUNT=$(jq 'map(.file) | unique | length' "$DATABASE_DIR/compile_commands.json")
if [ "$FILE_COUNT" -eq 0 ]; then
    echo "ERROR: There are no files to check"
    exit 1
fi

JOBS=$(nproc)
ERROR_FOUND=0

echo "Checking $FILE_COUNT files with $(cppcheck --version)."

# With "information", it also tells which cppcheck-suppress comments are not needed anymore
# cppcheck knows no macros of the compiler. Without __GNUC__, it cannot read the headers of the runtime engine, and without
# a processor, one of them has an #error. The processor does not matter for our code.
#
# These checks are disabled, because they do not find bugs:
# - constParameterPointer: the parameters of our API and of the commands of the shell
# - missingIncludeSystem: cppcheck does not need the headers of the system
# - checkersReport: it is only a summary
# - readdirCalled: readdir_r() is deprecated, and nobody shares a directory stream
# - usleepCalled: usleep() does what we need
#
# The messages about code that is not ours are removed below, and not with --suppress. This would also hide that cppcheck
# has stopped in one of its headers, and then nothing in our file is checked.
cppcheck -q -j "$JOBS" --inline-suppr \
    --project="$DATABASE_DIR/compile_commands.json" \
    -D__GNUC__ -DBUILD_TARGET_X86_64 \
    --template='cppcheck: {file}:{line}:{column}: {severity}: {message} [{id}]\n{code}' \
    --template-location='  {file}:{line}:{column}: note: {info}\n{code}' \
    --library=posix \
    --check-level=exhaustive \
    --enable=warning,style,performance,portability,information,missingInclude \
    --suppress=constParameterPointer \
    --suppress=missingIncludeSystem \
    --suppress=checkersReport \
    --suppress=readdirCalled \
    --suppress=usleepCalled \
    2> "$BUILD_DIR/cppcheck.err" || ERROR_FOUND=1

awk -f "$ROOT_DIR/scripts/cppcheck_filter.awk" "$BUILD_DIR/cppcheck.err" > "$BUILD_DIR/cppcheck.log"
if [ -s "$BUILD_DIR/cppcheck.log" ]; then
    cat "$BUILD_DIR/cppcheck.log"
    ERROR_FOUND=1
fi

echo "Checking $FILE_COUNT files with clang-tidy $(clang-tidy --version | grep -o 'version .*')."

# It also prints each command, even with -quiet
run-clang-tidy -quiet -j "$JOBS" -p "$DATABASE_DIR" -config-file="$ROOT_DIR/.clang-tidy" \
    > "$BUILD_DIR/clang-tidy.log" 2> "$BUILD_DIR/clang-tidy.err" || ERROR_FOUND=1

if [ "$ERROR_FOUND" -ne 0 ]; then
    cat "$BUILD_DIR/clang-tidy.log" "$BUILD_DIR/clang-tidy.err"
    echo "Static analysis failed."
    exit 1
fi
