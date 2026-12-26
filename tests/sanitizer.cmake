# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Build the tests with a sanitizer of clang. Include this before project().
#
# SANITIZER   Finds
# ON          memory errors, leaks and undefined behavior
# thread      data races between threads
# OFF         nothing

set(SANITIZER OFF CACHE STRING "Sanitizer for the tests: OFF, ON or thread")

# A wrong word would give the address sanitizer without a message
if(NOT SANITIZER MATCHES "^(ON|OFF|thread)$")
    message(FATAL_ERROR "SANITIZER is '${SANITIZER}'. It has to be OFF, ON or thread.")
endif()

if(SANITIZER STREQUAL "thread")
    string(APPEND CMAKE_C_FLAGS " -g -fno-omit-frame-pointer -fsanitize=thread")
elseif(SANITIZER)
    string(APPEND CMAKE_C_FLAGS
        " -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=undefined"
    )
endif()

# Do not look for undefined behavior in the code of others. Call this after the targets exist.
function(ocre_sanitizer_ignore)
    foreach(target ${ARGN})
        if(SANITIZER AND NOT SANITIZER STREQUAL "thread" AND TARGET ${target})
            target_compile_options(${target} PRIVATE -fno-sanitize=undefined)
        endif()
    endforeach()
endfunction()
