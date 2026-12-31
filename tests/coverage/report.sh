#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Make one coverage report for all the tests: the ones on Linux, and the ones in the simulators of NuttX and Zephyr.
# Build and run them before, on Linux with the CMakeLists.txt in this directory, and in a simulator with
# OCRE_TEST_COVERAGE=1.
#
# Usage: report.sh collect DATA.json BUILD_DIR...
#        report.sh report DIRECTORY DATA.json...
#        report.sh check DATA.json...
#
# "collect" reads what the programs in these build directories have written, and needs the compiler that has built them.
# "report" puts the data of several systems together, and writes the report to DIRECTORY, with a summary in summary.md.
# "check" also puts them together, and fails if there is a function that no test has executed. It prints their names.

set -e

usage() {
    echo "Usage: $0 collect DATA.json BUILD_DIR..."
    echo "       $0 report DIRECTORY DATA.json..."
    echo "       $0 check DATA.json..."
    exit 2
}

[ $# -ge 2 ] || usage

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
COMMAND="$1"
shift

if [ "$COMMAND" != "check" ]; then
    [ $# -ge 2 ] || usage
    OUTPUT="$1"
    shift
fi

# Before the work, and not after it
for TOOL in gcovr $([ "$COMMAND" = collect ] || echo jq); do
    command -v "$TOOL" > /dev/null || {
        echo "This needs $TOOL"
        exit 1
    }
done

TEMPORARY="$(mktemp -d)"
trap 'rm -rf "$TEMPORARY"' EXIT

# Usage: collect_one DATA.json BUILD_DIR
collect_one() {
    # NuttX is built in a tree of links to the sources, with the data next to them. The names of the sources are relative
    # to the application. The tool follows the links and then does not find the data, so give it a copy with real files.
    # Ocre also includes some sources of the runtime engine. The path is the same as in NuttX, because the unit tests
    # compile some of the files again, and their names are relative to the directory of the tests.
    if [ -d "$2/apps/system/ocre" ]; then
        SOURCES="$TEMPORARY/apps/system/ocre"
        OBJECTS="$SOURCES"
        PREFIX="ocre/"
        rm -rf "$SOURCES"
        PLATFORM="wamr/core/shared/platform"
        mkdir -p "$SOURCES/ocre" "$SOURCES/$PLATFORM"
        cp -rL "$2/apps/system/ocre/ocre/src" "$SOURCES/ocre/"
        cp -rL "$2/apps/system/ocre/$PLATFORM/." "$SOURCES/$PLATFORM/"
    else
        SOURCES="$ROOT"
        OBJECTS="$2"
        PREFIX=

        # A program of another user has its data in a directory of its own, without what the compiler has written
        find "$2" -path "*/other-user.coverage/*.gcda" | while IFS= read -r DATA; do
            NOTES="${DATA%.gcda}.gcno"
            ln -sf "/${NOTES#*/other-user.coverage/}" "$NOTES"
        done
    fi

    # Only the code of Ocre. A function in a header is there once for each file that includes it. A function that has a
    # version for each system, with #ifdef, stays separate for each line where it starts. Otherwise, nobody sees that one
    # of the versions is never executed.
    (cd "$SOURCES" && gcovr -r . --filter "${PREFIX}src/" --exclude "${PREFIX}src/uthash/" \
        --exclude "${PREFIX}src/core_json/" --exclude "${PREFIX}src/miniz/" \
        --merge-mode-functions separate -j "$(nproc)" --json "$TEMPORARY/one.json" "$OBJECTS")

    # A file has the same name on all the systems, which is also the one in the repository. A function has the one in the
    # source: src/programs/common/CMakeLists.txt and nuttx/ocre/Makefile build some of them again with other names. Some
    # tests do the same with #define, before they include a source file.
    grep -rhE '^#define ocre_[a-z0-9_]+[[:space:]]+[a-z0-9_]+$' --include='*.[ch]' "$ROOT/tests/unit" \
        "$ROOT/tests/signatures" |
        sed -E 's/^#define ([a-z0-9_]+)[[:space:]]+([a-z0-9_]+)$/s|"\2"|"\1"|g/' > "$TEMPORARY/names.sed"
    sed -E -f "$TEMPORARY/names.sed" -e "s|\"file\": *\"${PREFIX}src/|\"file\": \"src/|g" \
        -e 's/"ocre_(process|client)_((container|context)_|(create|destroy)_context"|(de)?initialize")/"ocre_\2/g' "$TEMPORARY/one.json" > "$1"

    if ! grep -q '"file": "src/' "$1"; then
        echo "There is no coverage data in $2. Set OCRE_TEST_COVERAGE=1 to build and to run the tests."
        exit 1
    fi
}

# Usage: merge DATA.json... -- OPTION...
merge() {
    FILES=
    for FILE in "$@"; do
        shift
        [ "$FILE" != "--" ] || break
        FILES="$FILES -a $FILE"
    done

    # shellcheck disable=SC2086
    gcovr -r "$ROOT" --merge-mode-functions separate $FILES "$@"
}

COUNT=0

case "$COMMAND" in
    collect)
        for DIRECTORY in "$@"; do
            COUNT=$((COUNT + 1))
            collect_one "$TEMPORARY/data$COUNT.json" "$(cd "$DIRECTORY" && pwd)"
        done
        merge "$TEMPORARY"/data*.json -- --json "$OUTPUT"
        ;;
    report)
        mkdir -p "$OUTPUT"
        merge "$@" -- --html-details "$OUTPUT/index.html" --json-summary "$TEMPORARY/summary.json" --txt-summary

        # This is a comment in each pull request, so only one line is visible, and a click opens the table
        jq -r 'def percent($total; $value): if $total == 0 then "-" else "\($value)%" end;
            def numbers: [percent(.line_total; .line_percent), percent(.function_total; .function_percent),
                percent(.branch_total; .branch_percent)];
            (numbers | "<details>\n<summary><b>Coverage:</b> lines \(.[0]), functions \(.[1]), branches \(.[2])</summary>\n"),
            "| File | Lines | Functions | Branches |\n|---|--:|--:|--:|",
            (.files[] | "| `\(.filename)` | \(numbers | join(" | ")) |"),
            "\n</details>"' "$TEMPORARY/summary.json" > "$OUTPUT/summary.md"
        ;;
    check)
        merge "$@" -- --json "$TEMPORARY/all.json"
        jq -r '.files[] | .file as $file | .functions[] | select(.execution_count == 0) | "\($file):\(.lineno): \(.name)()"' \
            "$TEMPORARY/all.json" > "$TEMPORARY/missing.txt"

        if [ -s "$TEMPORARY/missing.txt" ]; then
            echo "No test executes these functions. Add tests for them, or remove them:"
            cat "$TEMPORARY/missing.txt"
            exit 1
        fi

        # Without any function, the data is wrong
        jq -r '[.files[].functions[]] | length | if . > 0 then "The tests execute all \(.) functions."
            else error("There are no functions in the data") end' "$TEMPORARY/all.json"
        ;;
    *) usage ;;
esac
