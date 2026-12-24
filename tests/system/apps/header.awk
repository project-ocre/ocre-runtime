# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Write a program as a C header, formatted as our scripts want it. The input is the output of od.

BEGIN {
    printf "/**\n"
    printf " * @copyright Copyright (c) contributors to Project Ocre,\n"
    printf " * which has been established as Project Ocre a Series of LF Projects, LLC\n"
    printf " *\n"
    printf " * SPDX-License-Identifier: Apache-2.0\n"
    printf " */\n\n"
    printf "/* Generated from %s.c with \"make test-apps\". Do not edit. */\n\n", name
    printf "static const uint8_t %s_wasm[] = {", name
}
{
    for (i = 1; i <= NF; i++) {
        printf "%s0x%s,", count++ % 18 ? " " : "\n\t", $i
    }
}
END {
    printf "\n};\n"
}
