# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

add_library(OcrePlatform)

target_sources(OcrePlatform
    PRIVATE
    access.c
    at.c
    clock.c
    memory.c
    ../posix/file_alloc_read.c
    free_space.c
    ../posix/rename_new.c
    lstat.c
    path.c
    empty_input.c
    local.c
    lock.c
    random.c
    stream.c
)

if(CONFIG_OCRE_VFS_GPIO)
    target_sources(OcrePlatform
        PRIVATE
        gpio.c
    )
endif()

if(CONFIG_OCRE_VFS_RANDOM)
    target_sources(OcrePlatform
        PRIVATE
        random_try.c
    )
endif()

# The threads that the containers create. The runtime engine uses them, and has the functions and the header for this.
if(CONFIG_OCRE_CONTAINER_THREADS)
    target_sources(OcrePlatform
        PRIVATE
        container_threads.c
    )

    target_link_libraries(OcrePlatform
        PRIVATE
        vmlib
    )
endif()

# Only the drivers of the virtual files for the network use it
if(CONFIG_OCRE_VFS_TCP_CLIENT OR CONFIG_OCRE_VFS_TCP_SERVER OR CONFIG_OCRE_VFS_NET)
    target_sources(OcrePlatform
        PRIVATE
        bind_to_interface.c
    )
endif()

if(CONFIG_OCRE_VFS_TCP_CLIENT OR CONFIG_OCRE_VFS_TCP_SERVER OR CONFIG_OCRE_VFS_NET OR CONFIG_OCRE_REMOTE)
    target_sources(OcrePlatform
        PRIVATE
        ../posix/keep_alive.c
    )
endif()

add_subdirectory(.. OcrePlatformBase)

target_include_directories(OcrePlatform
    PUBLIC
    include
)

target_link_libraries(OcrePlatform
    PRIVATE
    zephyr_interface
    OcrePlatformBase
    OcreCommon
)

# Ensure generated headers are ready before compiling
add_dependencies(OcrePlatform zephyr_generated_headers)

# A library of Zephyr, because only its devicetree refers to the devices in it. The linker would leave them out.
if(CONFIG_OCRE_GPIO_LED_STRIP)
    zephyr_library_named(ocre_gpio_led_strip)
    zephyr_library_sources(gpio_led_strip.c)
endif()

# The encryption of the remote control
if(CONFIG_OCRE_REMOTE_WITHOUT_KEY)
    target_sources(OcrePlatform
        PRIVATE
        ../common/tls_none.c
    )
elseif(CONFIG_OCRE_REMOTE)
    target_sources(OcrePlatform
        PRIVATE
        ../common/tls_mbedtls.c
    )
endif()

# The signatures of the images
if(CONFIG_OCRE_SIGNATURE_P384 OR CONFIG_OCRE_SIGNATURE_P521)
    target_sources(OcrePlatform
        PRIVATE
        ecdsa.c
    )
endif()

# Separate, because it needs the HTTP client of Zephyr
if(CONFIG_OCRE_DOWNLOAD)
    add_library(OcrePlatformDownload)

    target_sources(OcrePlatformDownload
        PRIVATE
        download.c
    )

    target_link_libraries(OcrePlatformDownload
        PUBLIC
        OcrePlatformBase
        PRIVATE
        OcreCommon
        zephyr_interface
    )

    add_dependencies(OcrePlatformDownload zephyr_generated_headers)

    if(CONFIG_OCRE_DOWNLOAD_HTTPS)
        # The certificates that are trusted. If there are none, the application has to add them.
        foreach(file ${OCRE_HTTPS_CA_FILES})
            if(NOT IS_ABSOLUTE "${file}" OR NOT EXISTS "${file}")
                message(FATAL_ERROR "OCRE_HTTPS_CA_FILES: there is no file with the absolute path '${file}'")
            endif()
        endforeach()

        # With make, a file that is not in the list anymore changes nothing else
        file(CONFIGURE OUTPUT ca_certificates.list CONTENT "${OCRE_HTTPS_CA_FILES}\n" @ONLY)

        add_custom_command(OUTPUT ca_certificates.inc
            COMMAND ${PYTHON_EXECUTABLE} ${CMAKE_CURRENT_LIST_DIR}/../common/ca_certificates.py
                ${CMAKE_CURRENT_BINARY_DIR}/ca_certificates.inc ${OCRE_HTTPS_CA_FILES}
            DEPENDS ${CMAKE_CURRENT_LIST_DIR}/../common/ca_certificates.py ${OCRE_HTTPS_CA_FILES}
                ${CMAKE_CURRENT_BINARY_DIR}/ca_certificates.list
            COMMENT "Generating the certificates that are trusted"
            VERBATIM
        )

        target_sources(OcrePlatformDownload PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/ca_certificates.inc)
        target_include_directories(OcrePlatformDownload PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
    endif()
endif()
