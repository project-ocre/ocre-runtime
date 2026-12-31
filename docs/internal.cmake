# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# The comments of the internal headers, for the page Internal.rst. CMakeLists.txt includes this with OCRE_DOCS_INTERNAL.

# The result has its own directories, so nothing of it can be left in the website
set(HTML_DIR html-internal)
set(DOCTREES_DIR doctrees-internal)

# Always read everything again (-E): Sphinx does not forget what a page has declared in a namespace, so the second build
# would find all of it twice
set(SPHINX_OPTIONS -t internal -E)

# All the headers that are not public. A new one is found by itself.
get_filename_component(OCRE_ROOT ${CMAKE_CURRENT_LIST_DIR}/.. ABSOLUTE)
file(GLOB_RECURSE INTERNAL_HEADERS CONFIGURE_DEPENDS ${OCRE_ROOT}/src/*.h)
foreach(HEADER ${PUBLIC_HEADERS})
    get_filename_component(HEADER ${HEADER} ABSOLUTE)
    list(REMOVE_ITEM INTERNAL_HEADERS ${HEADER})
endforeach()

# The code of other projects
list(FILTER INTERNAL_HEADERS EXCLUDE REGEX "/src/(uthash|core_json|miniz|ocre/oci/miniz|ocre/sha256)/")

# Several headers can have the same name, and even the same functions, for example the ones of each system in
# src/platform. Doxygen would mix them. So it runs more than once, and each time all the names are different.
set(RUNS)
foreach(HEADER ${INTERNAL_HEADERS})
    get_filename_component(NAME ${HEADER} NAME)
    set(RUN 1)
    while(NAME IN_LIST NAMES_${RUN})
        math(EXPR RUN "${RUN} + 1")
    endwhile()
    list(APPEND NAMES_${RUN} ${NAME})
    list(APPEND HEADERS_${RUN} ${HEADER})
    list(APPEND RUNS ${RUN})
endforeach()
list(REMOVE_DUPLICATES RUNS)

set(DOXYGEN_STRIP_FROM_PATH ${OCRE_ROOT})
set(DOXYGEN_EXTRACT_STATIC YES)

# What is only there with these options. Doxygen does not read the headers that a header includes, so it needs
# OCRE_PLATFORM_HAS_ECDSA too. Sphinx does not know _Noreturn.
list(APPEND DOXYGEN_PREDEFINED CONFIG_OCRE_VFS=1 CONFIG_OCRE_DOWNLOAD_HTTPS=1 CONFIG_OCRE_SIGNATURE_P384=1
     CONFIG_OCRE_SIGNATURE_P521=1 OCRE_PLATFORM_HAS_ECDSA=1 _Noreturn=)

# Doxygen only tells that a comment is missing if the file has one. So the first line, where the license begins, becomes
# an empty comment for the file. And Sphinx does not understand the name that Doxygen gives to an enum without one in a
# structure.
set(DOXYGEN_INPUT_FILTER "sed -e '1s,/[*][*],/** @file */ /*,' -e 's/^\\([[:space:]][[:space:]]*enum\\) {/\\1 unnamed {/'")

# A function, a type, a macro or a variable without a comment is an error. A parameter or the member of a structure only
# needs one if its name is not enough, and Doxygen has no option for the members. So their warnings are ignored here.
set(DOXYGEN_WARN_IF_INCOMPLETE_DOC NO)
set(DOXYGEN_WARN_AS_ERROR NO)
set(IGNORED "[(]variable[)] of (struct|union) .* is not documented[.]$")

foreach(RUN ${RUNS})
    set(DOXYGEN_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/internal${RUN})
    set(DOXYGEN_WARN_LOGFILE ${DOXYGEN_OUTPUT_DIRECTORY}/warnings.log)
    doxygen_add_docs(doxygen-internal${RUN} ${HEADERS_${RUN}})
    add_custom_command(TARGET doxygen-internal${RUN} POST_BUILD
        COMMAND sh -c "! grep -Ev \"$1\" \"$2\"" sh ${IGNORED} ${DOXYGEN_WARN_LOGFILE}
        VERBATIM
    )
    list(APPEND DOXYGEN_TARGETS doxygen-internal${RUN})
    list(APPEND SPHINX_OPTIONS -D breathe_projects.internal${RUN}=${DOXYGEN_OUTPUT_DIRECTORY}/xml)
endforeach()
