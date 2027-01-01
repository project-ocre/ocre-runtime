# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# How to install the programs. The components are client, server, daemonless and keys. Both client and daemonless have a
# program called ocre, so none of them is a part of "make install". Use for example "cmake --install . --component server".

include(GNUInstallDirs)

# "make install" is for the Ocre Library: everything that an application needs to include <ocre/ocre.h> and to link
# with it. The runtime engine installs itself. tests/system/posix builds a program with the result.
install(
    TARGETS OcreCore OcreOci OcreRuntimeWamr OcreVfs OcreUtil OcrePlatform OcreCommon OcrePull OcrePlatformDownload
        OcrePlatformEcdsa
    DESTINATION lib
)

install(
    FILES
    ${CMAKE_CURRENT_LIST_DIR}/../src/ocre/include/ocre/ocre.h
    ${CMAKE_CURRENT_LIST_DIR}/../src/ocre/include/ocre/library.h
    ${CMAKE_CURRENT_LIST_DIR}/../src/ocre/include/ocre/context.h
    ${CMAKE_CURRENT_LIST_DIR}/../src/ocre/include/ocre/container.h
    ${CMAKE_CURRENT_LIST_DIR}/../src/common/include/ocre/common.h
    ${CMAKE_CURRENT_LIST_DIR}/../src/common/include/ocre/error.h
    ${CMAKE_CURRENT_LIST_DIR}/../src/vfs/include/ocre/vfs.h
    DESTINATION include/ocre
)

install(
    FILES ${CMAKE_CURRENT_LIST_DIR}/../src/runtime/include/ocre/runtime/vtable.h
    DESTINATION include/ocre/runtime
)

install(TARGETS ocre_cli DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT client EXCLUDE_FROM_ALL)
install(TARGETS ocred DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT server EXCLUDE_FROM_ALL)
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

function(ocre_add_license name file)
    file(READ ${file} text)
    file(APPEND ${OCRE_COPYRIGHT} "===== ${name} =====\n\n${text}\n")
endfunction()

set(OCRE_SOURCE_DIR ${CMAKE_CURRENT_LIST_DIR}/..)
set(OCRE_ENGINE_DIR ${OCRE_SOURCE_DIR}/wasm-micro-runtime)

ocre_add_license("Ocre" ${OCRE_SOURCE_DIR}/LICENSE)
ocre_add_license("uthash" ${OCRE_SOURCE_DIR}/src/uthash/LICENSE)

# The keys are only files of Ocre
file(MAKE_DIRECTORY ${OCRE_INSTALL_DIR}/keys)
file(WRITE ${OCRE_INSTALL_DIR}/keys/copyright "Ocre: https://github.com/project-ocre/ocre-runtime\n\n")
file(READ ${OCRE_SOURCE_DIR}/LICENSE text)
file(APPEND ${OCRE_INSTALL_DIR}/keys/copyright "===== Ocre =====\n\n${text}\n")

# The client only has what is above. It does not run any container.
configure_file(${OCRE_COPYRIGHT} ${OCRE_INSTALL_DIR}/client/copyright COPYONLY)

ocre_add_license("wasm-micro-runtime" ${OCRE_ENGINE_DIR}/LICENSE)
ocre_add_license("wasm-micro-runtime: attributions" ${OCRE_ENGINE_DIR}/ATTRIBUTIONS.md)
ocre_add_license("cloudabi-utils"
    ${OCRE_ENGINE_DIR}/core/iwasm/libraries/libc-wasi/sandboxed-system-primitives/src/LICENSE
)
ocre_add_license("sha256" ${OCRE_SOURCE_DIR}/src/ocre/sha256/LICENSE)
ocre_add_license("coreJSON" ${OCRE_SOURCE_DIR}/src/core_json/LICENSE)
ocre_add_license("miniz" ${OCRE_SOURCE_DIR}/src/miniz/LICENSE)

# The build of the runtime engine downloads this one, but not for all the processors
include(FetchContent)
FetchContent_GetProperties(simde)
if(simde_POPULATED)
    ocre_add_license("simde" ${simde_SOURCE_DIR}/COPYING)
endif()

# The manual pages are made from the documentation, with docs/build_man.sh. This needs Sphinx, which is not needed to
# build Ocre. So they are only installed if OCRE_MAN_DIR is the directory with the result. The script makes the ones of
# daemonless at the end, so without them, it has failed.
if(OCRE_MAN_DIR AND NOT IS_DIRECTORY ${OCRE_MAN_DIR}/daemonless)
    message(FATAL_ERROR "OCRE_MAN_DIR has no manual pages: '${OCRE_MAN_DIR}'. Create them with docs/build_man.sh")
elseif(NOT OCRE_MAN_DIR)
    message(STATUS "No manual pages are installed, because OCRE_MAN_DIR is not set")
endif()

# The manual pages and the licenses
function(ocre_install_documents component copyright)
    if(OCRE_MAN_DIR)
        file(GLOB manuals ${OCRE_MAN_DIR}/${component}/*.[1-9])
    endif()

    file(MAKE_DIRECTORY ${OCRE_INSTALL_DIR}/${component})

    # The section is the last character of the name
    foreach(manual ${manuals})
        get_filename_component(name ${manual} NAME)
        string(REGEX REPLACE ".*\\." "" section ${name})
        file(ARCHIVE_CREATE
            OUTPUT ${OCRE_INSTALL_DIR}/${component}/${name}.gz
            PATHS ${manual}
            FORMAT raw
            COMPRESSION GZip
        )
        install(FILES ${OCRE_INSTALL_DIR}/${component}/${name}.gz
            DESTINATION ${CMAKE_INSTALL_MANDIR}/man${section} COMPONENT ${component} EXCLUDE_FROM_ALL
        )
    endforeach()

    install(FILES ${copyright}
        DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/doc/ocre-${component} COMPONENT ${component} EXCLUDE_FROM_ALL
    )
endfunction()

function(ocre_install_service component service)
    configure_file(${OCRE_PACKAGES_DIR}/systemd/${service}.in ${OCRE_INSTALL_DIR}/${component}/${service} @ONLY)

    # This is never in lib64
    install(FILES ${OCRE_INSTALL_DIR}/${component}/${service}
        DESTINATION lib/systemd/system COMPONENT ${component} EXCLUDE_FROM_ALL
    )
endfunction()

ocre_install_documents(client ${OCRE_INSTALL_DIR}/client/copyright)
ocre_install_documents(server ${OCRE_COPYRIGHT})
ocre_install_documents(daemonless ${OCRE_COPYRIGHT})

ocre_install_service(server ocred.service)
ocre_install_service(daemonless ocre@.service)

# The user and the group of the daemon. Its service creates /var/lib/ocre.
install(FILES ${OCRE_PACKAGES_DIR}/sysusers/ocre.conf
    DESTINATION lib/sysusers.d COMPONENT server EXCLUDE_FROM_ALL
)

# The public keys of the Ocre project. Ocre always looks for them in this directory, also with another prefix.
file(GLOB OCRE_KEYS CONFIGURE_DEPENDS ${OCRE_PACKAGES_DIR}/keys/*.pem)
install(FILES ${OCRE_KEYS} DESTINATION /etc/ocre/trust COMPONENT keys EXCLUDE_FROM_ALL)
install(FILES ${OCRE_INSTALL_DIR}/keys/copyright
    DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/doc/ocre-keys COMPONENT keys EXCLUDE_FROM_ALL
)
