# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

add_library(OcrePlatform)

target_sources(OcrePlatform
    PRIVATE
    memory.c
    ../posix/file_alloc_read.c
    lstat.c
    lock.c
)

add_subdirectory(.. OcrePlatformBase)

target_include_directories(OcrePlatform
    PUBLIC
    include
)

target_link_libraries(OcrePlatform
    PRIVATE
    zephyr_interface
    OcrePlatformBase
)

if(CONFIG_OCRE_RP2350_PSRAM)
    set(PSRAM_SDK_DIR ${ZEPHYR_HAL_RPI_PICO_MODULE_DIR}/src/rp2_common/hardware_psram)

    # Nothing calls this code, except the initialization of Zephyr. The linker only keeps it if it is in a Zephyr library.
    zephyr_library_named(ocre_psram)

    # Zephyr does not build this part of the SDK
    zephyr_library_sources(
        psram_rp2350.c
        ${PSRAM_SDK_DIR}/psram.c
    )

    zephyr_library_include_directories(${PSRAM_SDK_DIR}/include)

    # The initialization of the SDK needs its own linker script
    set_property(SOURCE ${PSRAM_SDK_DIR}/psram.c APPEND PROPERTY
        COMPILE_DEFINITIONS PICO_RUNTIME_NO_INIT_PSRAM=1
    )
endif()

# Ensure generated headers are ready before compiling
add_dependencies(OcrePlatform zephyr_generated_headers)
