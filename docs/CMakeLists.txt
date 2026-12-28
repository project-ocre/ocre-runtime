# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

project(OcreDocs LANGUAGES NONE)

option(OCRE_DOCS_INTERNAL "Also document the internal functions, for developers of Ocre. Not for the website" OFF)

find_package(Doxygen)
if(NOT DOXYGEN_FOUND)
    message(FATAL_ERROR "Doxygen was not found. Install it first, for example with: apt install doxygen")
endif()

find_program(SPHINX_BUILD sphinx-build)
if(NOT SPHINX_BUILD)
    message(FATAL_ERROR
        "Sphinx (sphinx-build) was not found. Install it in a Python virtual environment, and activate it:\n"
        "  pip install -r ${CMAKE_CURRENT_LIST_DIR}/requirements.txt"
    )
endif()

# Doxygen reads the comments of the public headers. Sphinx makes the pages from its XML output.
set(DOXYGEN_GENERATE_HTML NO)
set(DOXYGEN_GENERATE_XML YES)
set(DOXYGEN_OPTIMIZE_OUTPUT_FOR_C YES)
set(DOXYGEN_QUIET YES)
set(DOXYGEN_WARN_AS_ERROR FAIL_ON_WARNINGS)
# The license at the top of a header is not the documentation of the first thing in it, and Breathe has no classes in C
set(DOXYGEN_INPUT_FILTER "sed -e '1s,/[*][*],/*,' -e 's/@class/@struct/'")

# Sphinx does not know the attributes of the compiler
set(DOXYGEN_MACRO_EXPANSION YES)
set(DOXYGEN_EXPAND_ONLY_PREDEF YES)
set(DOXYGEN_PREDEFINED "__attribute__(x)=")

set(PUBLIC_HEADERS
    ${CMAKE_CURRENT_LIST_DIR}/../src/common/include/ocre/common.h
    ${CMAKE_CURRENT_LIST_DIR}/../src/common/include/ocre/error.h
    ${CMAKE_CURRENT_LIST_DIR}/../src/ocre/include/ocre/ocre.h
    ${CMAKE_CURRENT_LIST_DIR}/../src/ocre/include/ocre/library.h
    ${CMAKE_CURRENT_LIST_DIR}/../src/ocre/include/ocre/context.h
    ${CMAKE_CURRENT_LIST_DIR}/../src/ocre/include/ocre/container.h
    ${CMAKE_CURRENT_LIST_DIR}/../src/runtime/include/ocre/runtime/vtable.h
    ${CMAKE_CURRENT_LIST_DIR}/../src/vfs/include/ocre/vfs.h
    ${CMAKE_CURRENT_LIST_DIR}/../src/shell/include/ocre/shell/shell.h
    ${CMAKE_CURRENT_LIST_DIR}/../src/programs/zephyr/include/ocre/shell/zephyr.h
)

doxygen_add_docs(doxygen ${PUBLIC_HEADERS})

set(DOXYGEN_TARGETS doxygen)
set(HTML_DIR html)
set(DOCTREES_DIR doctrees)
set(SPHINX_OPTIONS)

if(OCRE_DOCS_INTERNAL)
    include(internal.cmake)
endif()

# Sphinx finds what changed by itself, so this always runs
add_custom_target(docs ALL
    COMMAND ${SPHINX_BUILD} -b html -W --keep-going
        -d ${DOCTREES_DIR}
        -D breathe_projects.ocre=${CMAKE_CURRENT_BINARY_DIR}/xml
        ${SPHINX_OPTIONS}
        ${CMAKE_CURRENT_LIST_DIR} ${HTML_DIR}
    DEPENDS ${DOXYGEN_TARGETS}
    USES_TERMINAL
    VERBATIM
)
