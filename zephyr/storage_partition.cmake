# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

# The targets of the images only say what has to be done first. This file changes when an image is another one, so that
# the next build in the same directory has the new images.
if(OCRE_IMAGES)
    set(stored_names ${CMAKE_CURRENT_BINARY_DIR}/stored_names)

    add_custom_target(ocre_stored_names
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ocre-core/var/lib/ocre/images/names ${stored_names}
        BYPRODUCTS ${stored_names}
        VERBATIM
    )
    add_dependencies(ocre_stored_names ${OCRE_IMAGES})
endif()

add_custom_command(OUTPUT user_data.bin
    COMMAND littlefs-python create
        --block-size ${CONFIG_OCRE_STORAGE_PARTITION_BLOCK_SIZE}
        --fs-size ${CONFIG_OCRE_STORAGE_PARTITION_SIZE}
        ocre-core/var/lib user_data.bin
    DEPENDS ${OCRE_IMAGES} ${OCRE_PRELOADED_IMAGES} ${stored_names} OcreCore
    COMMENT "Generating user_data.bin"
    VERBATIM
)

if (CONFIG_OCRE_MERGE_HEX AND CONFIG_SOC_FAMILY_ESPRESSIF_ESP32)
    # These start from an image that esptool makes from zephyr.elf, and not from what zephyr.hex would have. The file
    # starts where "west flash" writes zephyr.bin.
    set(merged_bin ${PROJECT_BINARY_DIR}/merged.bin)

    add_custom_command(OUTPUT ${merged_bin}
        COMMAND esptool --chip ${CONFIG_SOC} merge-bin
            --target-offset ${CONFIG_BOOTLOADER_OFFSET_IN_FLASH}
            --output ${merged_bin}
            ${CONFIG_BOOTLOADER_OFFSET_IN_FLASH} ${PROJECT_BINARY_DIR}/${CONFIG_KERNEL_BIN_NAME}.bin
            ${CONFIG_OCRE_STORAGE_PARTITION_ADDR} user_data.bin
        # zephyr.bin is made in the same step as this one
        DEPENDS user_data.bin ${PROJECT_BINARY_DIR}/${CONFIG_KERNEL_BIN_NAME}.elf
        COMMENT "Generating merged.bin, with the firmware and the user data partition"
        VERBATIM
    )

    add_custom_target(user_data_partition ALL DEPENDS ${merged_bin})
elseif (CONFIG_OCRE_MERGE_HEX)
    add_custom_command(OUTPUT user_data.hex
        COMMAND bin2hex.py
            --offset ${CONFIG_OCRE_STORAGE_PARTITION_ADDR}
            user_data.bin user_data.hex
        DEPENDS user_data.bin
        VERBATIM
    )

    add_custom_target(user_data_partition ALL
        DEPENDS user_data.hex
        COMMENT "Generating user data partition (user_data.hex)"
        VERBATIM
    )

    set_property(GLOBAL APPEND PROPERTY HEX_FILES_TO_MERGE "${CMAKE_CURRENT_BINARY_DIR}/user_data.hex")
    set_property(GLOBAL APPEND PROPERTY HEX_FILES_TO_MERGE "zephyr.hex")
endif()

if (CONFIG_BOARD_NATIVE_SIM)
    # get the total flash size
    math(EXPR total_flash_size "${CONFIG_OCRE_STORAGE_PARTITION_ADDR} + ${CONFIG_OCRE_STORAGE_PARTITION_SIZE}")

    # convert to decimal if necessary
    math(EXPR flash_offset "${CONFIG_OCRE_STORAGE_PARTITION_ADDR}")

    # first we fill the total flash size with 0xff
    # then we rewrite the storage_partition
    add_custom_command(OUTPUT flash.bin
        COMMAND dd if=/dev/zero bs=${total_flash_size} count=1 | tr '\\0' '\\377' | dd of=${PROJECT_BINARY_DIR}/../flash.bin
        COMMAND dd if=user_data.bin of=${PROJECT_BINARY_DIR}/../flash.bin seek=1 bs=${flash_offset} conv=notrunc
        DEPENDS user_data.bin
        VERBATIM
    )

    add_custom_target(user_data_partition_native ALL
        DEPENDS flash.bin
        COMMENT "Generating user data partition (flash.bin)"
        VERBATIM
    )
endif()

# The application starts QEMU with this file as the memory of its flash, which has to have this size. The partition is at
# the beginning. The build only writes the file again if the images or Ocre have changed.
if (OCRE_QEMU_FLASH_SIZE)
    set(qemu_flash ${CMAKE_BINARY_DIR}/flash.bin)

    add_custom_command(OUTPUT ${qemu_flash}
        COMMAND ${CMAKE_COMMAND} -E copy user_data.bin ${qemu_flash}
        COMMAND truncate -s ${OCRE_QEMU_FLASH_SIZE} ${qemu_flash}
        DEPENDS user_data.bin
        VERBATIM
    )

    add_custom_target(user_data_partition_qemu ALL
        DEPENDS ${qemu_flash}
        COMMENT "Generating user data partition (flash.bin)"
        VERBATIM
    )
endif()
