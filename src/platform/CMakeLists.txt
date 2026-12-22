# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

add_library(OcrePlatformBase INTERFACE)

target_include_directories(OcrePlatform
    PUBLIC
    include
)

target_include_directories(OcrePlatformBase
    INTERFACE
    include
)
