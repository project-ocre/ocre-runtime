# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Some of these tests are for the code of another system. On Linux, the functions of that system are fakes.
ocre_add_unit_tests(platform OcrePlatform OcreCommon)

target_link_libraries(test_download OcrePlatformDownload)

foreach(name ${OCRE_UNIT_TESTS})
    if(name MATCHES "zephyr")
        target_include_directories(test_${name} BEFORE PRIVATE zephyr)
    endif()
endforeach()
