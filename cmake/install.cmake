# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# How to install the programs. The daemon and daemonless are two components, because both have a program called ocre. So
# none of them is a part of "make install". Use for example "cmake --install . --component daemon".

include(GNUInstallDirs)

install(TARGETS ocred ocre_cli DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT daemon EXCLUDE_FROM_ALL)
install(TARGETS ocre DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT daemonless EXCLUDE_FROM_ALL)

# The services and the manual pages are about the paths of the system
if(NOT OCRE_SYSTEM_PATHS)
    return()
endif()

file(STRINGS ${CMAKE_CURRENT_LIST_DIR}/../src/common/version.h OCRE_VERSION REGEX "OCRE_VERSION_STRING")
string(REGEX REPLACE ".*\"(.*)\".*" "\\1" OCRE_VERSION "${OCRE_VERSION}")

set(OCRE_PACKAGES_DIR ${CMAKE_CURRENT_LIST_DIR}/../packages)
set(OCRE_INSTALL_DIR ${CMAKE_CURRENT_BINARY_DIR}/install)

# The licenses of everything that is linked into the programs
set(OCRE_COPYRIGHT ${OCRE_INSTALL_DIR}/copyright)
file(WRITE ${OCRE_COPYRIGHT} "Ocre: https://github.com/project-ocre/ocre-runtime\n\n")

set(OCRE_LICENSES
    LICENSE
    wasm-micro-runtime/LICENSE
    wasm-micro-runtime/ATTRIBUTIONS.md
    src/ipc/zcbor/LICENSE
    src/uthash/LICENSE
    src/shell/sha256/LICENSE
)
list(TRANSFORM OCRE_LICENSES PREPEND ${CMAKE_CURRENT_LIST_DIR}/../)

# The build of the runtime engine downloads this one, but not for all the processors
include(FetchContent)
FetchContent_GetProperties(simde)
if(simde_POPULATED)
    list(APPEND OCRE_LICENSES ${simde_SOURCE_DIR}/COPYING)
endif()

foreach(license ${OCRE_LICENSES})
    cmake_path(GET license PARENT_PATH name)
    cmake_path(GET name FILENAME name)
    file(READ ${license} text)
    file(APPEND ${OCRE_COPYRIGHT} "===== ${name} =====\n\n${text}\n")
endforeach()

# This part of the manual is the same for the daemon and daemonless
file(READ ${OCRE_PACKAGES_DIR}/man/commands.in OCRE_MAN_COMMANDS)

function(ocre_install_service component service manuals)
    # The section is the last character of the name
    foreach(manual ${manuals})
        string(REGEX REPLACE ".*\\." "" section ${manual})
        configure_file(${OCRE_PACKAGES_DIR}/man/${component}/${manual}.in ${OCRE_INSTALL_DIR}/${component}/${manual} @ONLY)
        file(ARCHIVE_CREATE
            OUTPUT ${OCRE_INSTALL_DIR}/${component}/${manual}.gz
            PATHS ${OCRE_INSTALL_DIR}/${component}/${manual}
            FORMAT raw
            COMPRESSION GZip
        )
        install(FILES ${OCRE_INSTALL_DIR}/${component}/${manual}.gz
            DESTINATION ${CMAKE_INSTALL_MANDIR}/man${section} COMPONENT ${component} EXCLUDE_FROM_ALL
        )
    endforeach()

    configure_file(${OCRE_PACKAGES_DIR}/systemd/${service}.in ${OCRE_INSTALL_DIR}/${component}/${service} @ONLY)

    # This is never in lib64
    install(FILES ${OCRE_INSTALL_DIR}/${component}/${service}
        DESTINATION lib/systemd/system COMPONENT ${component} EXCLUDE_FROM_ALL
    )

    install(FILES ${OCRE_COPYRIGHT}
        DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/doc/ocre-${component} COMPONENT ${component} EXCLUDE_FROM_ALL
    )

    # The volumes can have files that only root should read
    install(DIRECTORY DESTINATION /var/lib/ocre
        DIRECTORY_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE
        COMPONENT ${component} EXCLUDE_FROM_ALL
    )
endfunction()

ocre_install_service(daemon ocred.service "ocre.1;ocred.8")
ocre_install_service(daemonless ocre.service "ocre.1")
