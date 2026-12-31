# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

add_library(OcrePlatform)

target_sources(OcrePlatform
    PRIVATE
    access.c
    bind_to_interface.c
    clock.c
    keep_alive.c
    memory.c
    log.c
    file_mmap.c
    # file_alloc_read.c
    free_space.c
    rename_new.c
    wait_for_space.c
    reserve_space.c
    lstat.c
    path.c
    local.c
    peer.c
    pipe.c
    terminal.c
    empty_input.c
    lock.c
    random.c
    random_try.c
    ../linux/local_is_read.c
)

add_subdirectory(.. OcrePlatformBase)

target_include_directories(OcrePlatform
    PUBLIC
    include
)

target_link_libraries(OcrePlatform
    PRIVATE
    OcreCommon
    OcrePlatformBase
)

# Size of the log of each container, in bytes. The default is in config.h.
if (DEFINED OCRE_CONTAINER_LOG_SIZE)
    target_compile_definitions(OcrePlatform PUBLIC CONFIG_OCRE_CONTAINER_LOG_SIZE=${OCRE_CONTAINER_LOG_SIZE})
endif()

# The Ocre Library loads the containers again after a restart. The programs for Linux do this in another way.
if (OCRE_KEEP_CONTAINERS)
    target_compile_definitions(OcrePlatform PUBLIC CONFIG_OCRE_KEEP_CONTAINERS=1)
endif()

# For the packages of the distributions
if (OCRE_SYSTEM_PATHS)
    target_compile_definitions(OcrePlatform PUBLIC
        CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY="/var/lib/ocre"
        CONFIG_OCRE_CONFIG_DIRECTORY="/etc/ocre"
    )
endif()

# Separate, because only some programs need it. So the Ocre Library does not depend on libcurl.
find_package(CURL REQUIRED)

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
    CURL::libcurl
)

# Separate for the same reason. libcurl normally needs OpenSSL too.
find_package(OpenSSL REQUIRED)

add_library(OcrePlatformTls)

target_sources(OcrePlatformTls
    PRIVATE
    tls.c
)

target_link_libraries(OcrePlatformTls
    PUBLIC
    OcrePlatformBase
    PRIVATE
    OpenSSL::SSL
)

# The signatures of the images. Separate, so that OcrePlatform alone does not need OpenSSL.
add_library(OcrePlatformEcdsa)

target_sources(OcrePlatformEcdsa
    PRIVATE
    ecdsa.c
)

target_include_directories(OcrePlatformEcdsa
    PRIVATE
    # Which types of keys there are
    include
)

target_link_libraries(OcrePlatformEcdsa
    PUBLIC
    OcrePlatformBase
    PRIVATE
    OpenSSL::Crypto
)
