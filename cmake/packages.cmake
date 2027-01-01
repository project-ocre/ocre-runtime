# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Packages for the distributions of Linux. Check docs/using/Packages.md.

set(CPACK_PACKAGE_NAME ocre)
set(CPACK_PACKAGE_VENDOR "Project Ocre")
set(CPACK_PACKAGE_CONTACT "Project Ocre <Ocre-TSC@lists.lfedge.org>")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/project-ocre/ocre-runtime")

# A package that is not from a release has a lower version than the next one, so the release replaces it
set(OCRE_PACKAGE_VERSION "" CACHE STRING "The version of the packages. If it is empty, it is the one of Ocre")
set(CPACK_PACKAGE_VERSION ${OCRE_VERSION})

if(OCRE_PACKAGE_VERSION)
    set(CPACK_PACKAGE_VERSION ${OCRE_PACKAGE_VERSION})
endif()

set(CPACK_PACKAGING_INSTALL_PREFIX ${CMAKE_INSTALL_PREFIX})
set(CPACK_STRIP_FILES TRUE)

# One package for each component
set(CPACK_COMPONENTS_ALL client server daemonless keys)
set(CPACK_COMPONENTS_GROUPING IGNORE)
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_RPM_COMPONENT_INSTALL ON)

set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_RELEASE 1)
set(CPACK_DEBIAN_PACKAGE_SECTION admin)

# This finds libcurl, OpenSSL and the C library, and which versions are needed
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)

set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
set(CPACK_RPM_PACKAGE_RELEASE 1)
set(CPACK_RPM_PACKAGE_RELEASE_DIST ON)
# CPack has only one for all the packages. ocre-client only needs a part of it, and ocre-keys only the first one.
set(CPACK_RPM_PACKAGE_LICENSE "Apache-2.0 AND Apache-2.0 WITH LLVM-exception AND BSD-1-Clause AND BSD-2-Clause AND CC0-1.0 AND MIT")

# These belong to other packages
set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
    /usr/lib/systemd
    /usr/lib/systemd/system
    /usr/lib/sysusers.d
    /usr/share/doc
    /usr/share/man
    /usr/share/man/man1
    /usr/share/man/man7
    /usr/share/man/man8
)

function(ocre_add_package component summary description)
    string(TOUPPER ${component} COMPONENT)

    set(CPACK_COMPONENT_${COMPONENT}_DESCRIPTION "${summary}\n${description}" PARENT_SCOPE)
    set(CPACK_DEBIAN_${COMPONENT}_PACKAGE_NAME ocre-${component} PARENT_SCOPE)
    set(CPACK_RPM_${COMPONENT}_PACKAGE_NAME ocre-${component} PARENT_SCOPE)
    set(CPACK_RPM_${COMPONENT}_PACKAGE_SUMMARY "${summary}" PARENT_SCOPE)
    set(CPACK_RPM_${COMPONENT}_PACKAGE_DESCRIPTION "${description}" PARENT_SCOPE)
endfunction()

# Only for the packages with a service
function(ocre_add_scripts component)
    string(TOUPPER ${component} COMPONENT)
    set(deb ${OCRE_PACKAGES_DIR}/deb/${component})
    set(rpm ${OCRE_PACKAGES_DIR}/rpm/${component})

    set(CPACK_DEBIAN_${COMPONENT}_PACKAGE_CONTROL_EXTRA
        "${deb}/postinst;${deb}/prerm;${deb}/postrm" PARENT_SCOPE
    )
    set(CPACK_RPM_${COMPONENT}_POST_INSTALL_SCRIPT_FILE ${rpm}/post PARENT_SCOPE)
    set(CPACK_RPM_${COMPONENT}_PRE_UNINSTALL_SCRIPT_FILE ${rpm}/preun PARENT_SCOPE)
    set(CPACK_RPM_${COMPONENT}_POST_UNINSTALL_SCRIPT_FILE ${rpm}/postun PARENT_SCOPE)
endfunction()

set(CPACK_RPM_CLIENT_PRE_INSTALL_SCRIPT_FILE ${OCRE_PACKAGES_DIR}/rpm/client/pre)

ocre_add_package(client
    "Control containers on this computer or another one"
    "Ocre runs containers from OCI images, whose programs are WebAssembly. This package has the ocre command, which controls the ones of a daemon: the package ocre-server on this computer or another one, or a device with NuttX or Zephyr."
)

ocre_add_package(server
    "Containers for small devices, with a daemon"
    "Ocre runs containers from OCI images, whose programs are WebAssembly. In this package, the ocred daemon runs them. The ocre command of the package ocre-client controls it, on this computer or from another one."
)
ocre_add_scripts(server)

ocre_add_package(daemonless
    "Containers for small devices, without a daemon"
    "Ocre runs containers from OCI images, whose programs are WebAssembly. In this package, there is no program that is always running, except for the containers."
)
ocre_add_scripts(daemonless)

# No other package needs or recommends it: the user decides to trust the project. The keys are not configuration files for
# dpkg and rpm, because these would keep a key that a new version does not have anymore. For rpm, CPack could decide this by itself in a
# newer version, because of the absolute path. The test of the packages would notice it.
ocre_add_package(keys
    "Public keys of the Ocre project, for signed images"
    "With these keys, Ocre can check that an image comes from the Ocre project, such as the samples. They are for ocre-server and ocre-daemonless. The package does not change which images are accepted: for this, there is the option --only-signed-images."
)
set(CPACK_DEBIAN_KEYS_PACKAGE_ARCHITECTURE all)
set(CPACK_RPM_KEYS_PACKAGE_ARCHITECTURE noarch)

# Both have the program /usr/bin/ocre
set(CPACK_DEBIAN_CLIENT_PACKAGE_CONFLICTS ocre-daemonless)
set(CPACK_DEBIAN_DAEMONLESS_PACKAGE_CONFLICTS ocre-client)
set(CPACK_RPM_CLIENT_PACKAGE_CONFLICTS ocre-daemonless)
set(CPACK_RPM_DAEMONLESS_PACKAGE_CONFLICTS ocre-client)

# The server also works alone, for a device that is only controlled from another computer. The certificates are for the
# downloads, which the client never does. In Fedora, they come with OpenSSL. If the packages are in a repository, apt
# installs what is recommended. So ocre-daemonless is there too, because ocre-client would remove it.
set(CPACK_DEBIAN_SERVER_PACKAGE_RECOMMENDS "ocre-client | ocre-daemonless, ca-certificates")
set(CPACK_DEBIAN_DAEMONLESS_PACKAGE_RECOMMENDS ca-certificates)
set(CPACK_RPM_SERVER_PACKAGE_RECOMMENDS ocre-client)

# This creates the user of the daemon. In Fedora, rpm does it by itself.
set(CPACK_DEBIAN_SERVER_PACKAGE_DEPENDS "systemd | systemd-standalone-sysusers | systemd-sysusers")

include(CPack)
