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

# It can also come from the environment, and Zephyr only reads that later
set(OCRE_FIRMWARE_BOARD "${BOARD}")
if(NOT OCRE_FIRMWARE_BOARD)
    set(OCRE_FIRMWARE_BOARD "$ENV{BOARD}")
endif()

# In a simulator, https should work without more options. Its memory is large enough for all the authorities of a release.
# For a board, the user chooses them.
if(NOT DEFINED OCRE_HTTPS_CA_FILES AND OCRE_FIRMWARE_BOARD MATCHES "^(native_sim|mps2/an521)")
    set(OCRE_HTTPS_CA_FILES)
    set(OCRE_FIRMWARE_MISSING_CA_FILES)
    file(STRINGS ../certificates.conf OCRE_FIRMWARE_CA_FILES REGEX "^/")
    foreach(file ${OCRE_FIRMWARE_CA_FILES})
        if(EXISTS "${file}")
            list(APPEND OCRE_HTTPS_CA_FILES "${file}")
        else()
            list(APPEND OCRE_FIRMWARE_MISSING_CA_FILES "${file}")
        endif()
    endforeach()
    set(OCRE_FIRMWARE_DEFAULT_CA_FILES TRUE)
endif()

# In QEMU, the flash is in the PSRAM, and this is a file of the computer. So its content is still there after a restart.
if(OCRE_FIRMWARE_BOARD MATCHES "^mps2/an521")
    set(OCRE_QEMU_FLASH_SIZE 16777216)
    list(APPEND QEMU_EXTRA_FLAGS
        -object memory-backend-file,id=psram,size=${OCRE_QEMU_FLASH_SIZE},mem-path=${CMAKE_BINARY_DIR}/flash.bin,share=on
        -machine memory-backend=psram)
endif()

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})

project (ocre_sample_firmware)

# "west build -t run" makes only the program, and not the file with the images
foreach(target run_qemu debugserver_qemu)
    if(TARGET ${target} AND TARGET user_data_partition_qemu)
        add_dependencies(${target} user_data_partition_qemu)
    endif()
endforeach()

if(OCRE_FIRMWARE_DEFAULT_CA_FILES AND CONFIG_OCRE_DOWNLOAD_HTTPS)
    list(LENGTH OCRE_HTTPS_CA_FILES count)
    set(text "It trusts ${count} certificate authorities for https, from src/samples/firmware/certificates.conf")
    list(LENGTH OCRE_FIRMWARE_MISSING_CA_FILES count)
    if(count)
        string(APPEND text ". This computer does not have the files of ${count} others")
    endif()
    message(STATUS "${text}")
endif()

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
