# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# In QEMU, load also the images, and not only the program. This does not affect the other boards. Include it before
# Zephyr.

set(QEMU_KERNEL_OPTION "-device;loader,file=${CMAKE_BINARY_DIR}/zephyr/merged.hex")

# "west build -t run" makes only the program, and not the file with the images. The targets are only there at the end.
function(make_images_before_qemu)
    if(TARGET run_qemu AND TARGET mergehex)
        add_dependencies(run_qemu mergehex)
    endif()
endfunction()

cmake_language(DEFER CALL make_images_before_qemu)
