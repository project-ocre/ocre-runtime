# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Remove the messages of cppcheck about code that is not ours. Everything else is an error, also what this does not
# understand.
#
# A message has several lines. The first one is "cppcheck: PATH:LINE:COLUMN: SEVERITY: TEXT [CHECK]", because of the
# template in check_static_analysis.sh. The next ones show the source code and other places.

/^cppcheck: / {
    ours = $0 !~ /^cppcheck: [^:]*\/(wasm-micro-runtime|core_json|miniz|p256-m)\//

    # These checks tell that cppcheck could not read a file

    stopped = /\[(cppcheckError|cppcheckLimit|instantiationError|internalAstError|internalError|preprocessorErrorDirective|syntaxError|unknownMacro)\]$/

    shown = ours || stopped
    if (stopped)
        print "cppcheck has not checked the complete file, because of this:"
}

NR == 1 && !/^cppcheck: / { shown = 1 }

shown
