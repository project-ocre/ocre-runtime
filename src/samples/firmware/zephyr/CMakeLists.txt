# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# This file is to be used to build a zephyr firmware with the ocre command in its shell
# automatically uses the ocre module in the parent directory

cmake_minimum_required(VERSION 3.20.0)

# comment out to use the ocre module provided by zephyr
list(APPEND ZEPHYR_EXTRA_MODULES ${CMAKE_CURRENT_LIST_DIR}/../../../..)

# Include custom boards and shields
list(APPEND BOARD_ROOT ${CMAKE_CURRENT_LIST_DIR})

# append the fstab overlay file to the list of DTC overlay files
list(APPEND EXTRA_DTC_OVERLAY_FILE fstab.overlay)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})

project (ocre_sample_firmware)

target_sources(app
    PRIVATE
    service.c
    shell.c
)

# The driver of the Wi-Fi chip expects this from the application, instead of the files of "west blobs fetch"
if(CONFIG_AIROC_WIFI_CUSTOM AND CONFIG_BOARD_PICO_PLUS2_RP2350B_M33_0_W)
    set(CYW43_DRIVER_DIR "${ZEPHYR_BASE}/../modules/lib/cyw43-driver" CACHE PATH
        "The source code of github.com/georgerobotics/cyw43-driver")

    target_sources(app PRIVATE cyw43439/firmware.c)
    zephyr_include_directories(cyw43439 "${CYW43_DRIVER_DIR}/firmware")

    # Whoever gets the firmware has to get this too
    configure_file(cyw43439/LICENCE.cypress ${CMAKE_BINARY_DIR}/LICENCE.cypress COPYONLY)
endif()

target_link_libraries(app
    PUBLIC
    OcreCore
    OcreShell
)

target_link_libraries(OcreShell
    PUBLIC
    zephyr_interface
    OcreCore
)

if(CONFIG_WIFI_ESP32)
    # Who gets the firmware has to get these too: the license of the libraries, and of the part with source code
    configure_file(${ZEPHYR_HAL_ESPRESSIF_MODULE_DIR}/zephyr/blobs/license.txt
        ${CMAKE_BINARY_DIR}/LICENSE-hal_espressif.txt COPYONLY)
    configure_file(${ZEPHYR_HAL_ESPRESSIF_MODULE_DIR}/components/wpa_supplicant/README
        ${CMAKE_BINARY_DIR}/LICENSE-wpa_supplicant.txt COPYONLY)
endif()
