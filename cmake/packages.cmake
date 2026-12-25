# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Packages for the distributions of Linux. Check docs/Packages.md.

set(CPACK_PACKAGE_NAME ocre)
set(CPACK_PACKAGE_VENDOR "Project Ocre")
set(CPACK_PACKAGE_CONTACT "Project Ocre <Ocre-TSC@lists.lfedge.org>")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/project-ocre/ocre-runtime")
set(CPACK_PACKAGE_VERSION ${OCRE_VERSION})
set(CPACK_PACKAGING_INSTALL_PREFIX ${CMAKE_INSTALL_PREFIX})
set(CPACK_STRIP_FILES TRUE)

# One package for each component
set(CPACK_COMPONENTS_ALL daemon daemonless)
set(CPACK_COMPONENTS_GROUPING IGNORE)
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_RPM_COMPONENT_INSTALL ON)

set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_RELEASE 1)
set(CPACK_DEBIAN_PACKAGE_SECTION admin)

# This finds libcurl and the C library, and which versions are needed
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)

set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
set(CPACK_RPM_PACKAGE_RELEASE 1)
set(CPACK_RPM_PACKAGE_RELEASE_DIST ON)
set(CPACK_RPM_PACKAGE_LICENSE "Apache-2.0 AND Apache-2.0 WITH LLVM-exception AND BSD-1-Clause AND BSD-2-Clause AND ISC AND MIT")

# These belong to other packages
set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
    /usr/lib/systemd
    /usr/lib/systemd/system
    /usr/share/doc
    /usr/share/man
    /usr/share/man/man1
    /usr/share/man/man8
    /var
    /var/lib
)

function(ocre_add_package component other service summary description)
    string(TOUPPER ${component} COMPONENT)
    set(OCRE_SERVICE ${service})
    set(scripts ${CMAKE_CURRENT_BINARY_DIR}/packages/${component})

    # Commands for when the package is removed
    if(component STREQUAL "daemonless")
        # Also if the service is not used
        set(OCRE_STOP_CONTAINERS "${CMAKE_INSTALL_FULL_BINDIR}/ocre shutdown || true")
    else()
        set(OCRE_STOP_CONTAINERS ":")
    endif()

    foreach(script deb/postinst deb/prerm deb/postrm rpm/post rpm/preun rpm/postun)
        configure_file(${OCRE_PACKAGES_DIR}/${script}.in ${scripts}/${script} @ONLY)
    endforeach()

    set(CPACK_COMPONENT_${COMPONENT}_DESCRIPTION "${summary}\n${description}" PARENT_SCOPE)

    set(CPACK_DEBIAN_${COMPONENT}_PACKAGE_NAME ocre-${component} PARENT_SCOPE)
    set(CPACK_DEBIAN_${COMPONENT}_PACKAGE_CONFLICTS ocre-${other} PARENT_SCOPE)
    set(CPACK_DEBIAN_${COMPONENT}_PACKAGE_RECOMMENDS ca-certificates PARENT_SCOPE)
    set(CPACK_DEBIAN_${COMPONENT}_PACKAGE_CONTROL_EXTRA
        "${scripts}/deb/postinst;${scripts}/deb/prerm;${scripts}/deb/postrm" PARENT_SCOPE
    )

    set(CPACK_RPM_${COMPONENT}_PACKAGE_NAME ocre-${component} PARENT_SCOPE)
    set(CPACK_RPM_${COMPONENT}_PACKAGE_SUMMARY "${summary}" PARENT_SCOPE)
    set(CPACK_RPM_${COMPONENT}_PACKAGE_DESCRIPTION "${description}" PARENT_SCOPE)
    set(CPACK_RPM_${COMPONENT}_PACKAGE_CONFLICTS ocre-${other} PARENT_SCOPE)
    set(CPACK_RPM_${COMPONENT}_POST_INSTALL_SCRIPT_FILE ${scripts}/rpm/post PARENT_SCOPE)
    set(CPACK_RPM_${COMPONENT}_PRE_UNINSTALL_SCRIPT_FILE ${scripts}/rpm/preun PARENT_SCOPE)
    set(CPACK_RPM_${COMPONENT}_POST_UNINSTALL_SCRIPT_FILE ${scripts}/rpm/postun PARENT_SCOPE)
endfunction()

ocre_add_package(daemon daemonless ocred.service
    "WebAssembly containers for small devices, with a daemon"
    "Ocre runs containers that are WebAssembly programs. In this package, the ocred daemon controls them."
)

ocre_add_package(daemonless daemon ocre.service
    "WebAssembly containers for small devices, without a daemon"
    "Ocre runs containers that are WebAssembly programs. In this package, there is no program that is always running, except for the containers."
)

include(CPack)
