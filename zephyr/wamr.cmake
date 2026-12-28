# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Determine the ISA of the target and set appropriately

if (DEFINED CONFIG_ISA_THUMB2)
    set (TARGET_ISA THUMBV8M)
elseif (DEFINED CONFIG_CPU_CORTEX_M)
    set(TARGET_ISA THUMB)
elseif (DEFINED CONFIG_ARM64)
    set(TARGET_ISA AARCH64)
elseif (DEFINED CONFIG_ISA_ARM)
    set(TARGET_ISA ARM)
elseif (DEFINED CONFIG_X86_64)
    set(TARGET_ISA X86_64)
elseif (DEFINED CONFIG_X86)
    set(TARGET_ISA X86_32)
elseif (DEFINED CONFIG_XTENSA)
    set(TARGET_ISA XTENSA)
elseif (DEFINED CONFIG_RISCV)
    if (DEFINED CONFIG_64BIT)
        set(TARGET_ISA RISCV64)
    else()
        set(TARGET_ISA RISCV32)
    endif()
elseif (DEFINED CONFIG_ARCH_POSIX)
    execute_process(
        COMMAND uname -m
        OUTPUT_VARIABLE UNAME_M
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    if (UNAME_M MATCHES "^(arm64|aarch64)")
        set (TARGET_ISA "AARCH64")
    elseif (UNAME_M STREQUAL "riscv64")
        set (TARGET_ISA "RISCV64")
    elseif (UNAME_M STREQUAL "i686")
        set (TARGET_ISA "X86_32")
    elseif (UNAME_M STREQUAL "x86_64")
        # For x86_64, check if building 32-bit or 64-bit
        if (DEFINED CONFIG_64BIT)
            set (TARGET_ISA "X86_64")
        else ()
            set (TARGET_ISA "X86_32")
        endif ()
    else ()
        message(SEND_ERROR "Unsupported build target platform!")
    endif ()
else ()
    message(FATAL_ERROR "Unsupported ISA: ${CONFIG_ARCH}")
endif ()
message("Selected target ISA: ${TARGET_ISA}")

# WAMR Options
set(WAMR_BUILD_PLATFORM "zephyr")
set(WAMR_BUILD_TARGET ${TARGET_ISA})
set(WAMR_BUILD_INTERP 1)
set(WAMR_BUILD_FAST_INTERP 1)
if (CONFIG_OCRE_WAMR_AOT)
    set(WAMR_BUILD_AOT 1)
else()
    set(WAMR_BUILD_AOT 0)
endif()
set(WAMR_BUILD_JIT 0)
set(WAMR_BUILD_LIBC_BUILTIN 0)
set(WAMR_BUILD_LIBC_WASI 1)
set(WAMR_BUILD_LIB_WASI_THREADS 1)
set(WAMR_BUILD_LIB_PTHREAD 0)
set(WAMR_BUILD_REF_TYPES 1)
if (CONFIG_OCRE_SHARED_HEAP)
    set(WAMR_BUILD_SHARED_HEAP 1)
else()
    set(WAMR_BUILD_SHARED_HEAP 0)
endif()
set(WASM_ENABLE_LOG 1)

# The threads that the containers create come from src/platform/zephyr/container_threads.c. The runtime engine has to
# know how many there are, and it must not ask for a larger stack than they have.
if(CONFIG_OCRE_CONTAINER_THREADS)
    add_definitions(
        -DBH_ZEPHYR_THREAD_POOL_MAX_THREADS=${CONFIG_OCRE_CONTAINER_THREADS}
        -DAPP_THREAD_STACK_SIZE_DEFAULT=${CONFIG_OCRE_CONTAINER_THREAD_STACK_SIZE}
        -DAPP_THREAD_STACK_SIZE_MIN=${CONFIG_OCRE_CONTAINER_THREAD_STACK_SIZE}
    )
endif()

enable_language (ASM)

set (WAMR_BUILD_PLATFORM "zephyr")

set (WAMR_ROOT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../wasm-micro-runtime)

include (${WAMR_ROOT_DIR}/build-scripts/runtime_lib.cmake)

# This one includes the file of the runtime engine that it replaces
list(FILTER WAMR_RUNTIME_LIB_SOURCE EXCLUDE REGEX "/zephyr_thread\\.c$")
list(APPEND WAMR_RUNTIME_LIB_SOURCE ${CMAKE_CURRENT_LIST_DIR}/../src/platform/zephyr/thread.c)

add_library(vmlib)
target_sources(vmlib PRIVATE
    ${WAMR_RUNTIME_LIB_SOURCE})

target_include_directories(vmlib PRIVATE ${WAMR_ROOT_DIR}/core/shared/platform/zephyr)

# Ensure generated headers (e.g. heap_constants.h) are ready before compiling
# the library. Zephyr adds this dependency for its own libraries automatically,
# but parallel builds can race when the library is added via add_subdirectory.
add_dependencies(vmlib zephyr_generated_headers)

target_link_libraries(vmlib zephyr_interface LITTLEFS)

get_property(dirs DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY INCLUDE_DIRECTORIES)
target_include_directories(vmlib PUBLIC ${dirs})

get_property(defs DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY COMPILE_DEFINITIONS)
target_compile_definitions(vmlib PRIVATE ${defs})

if(CONFIG_SOC_FAMILY_ESPRESSIF_ESP32)
    # Its module defines this for all the files, but the runtime engine would then expect ESP-IDF instead of Zephyr
    target_compile_options(vmlib PRIVATE -UESP_PLATFORM)
endif()

if(CONFIG_XTENSA)
    # It has no atomic operations with 64 bits. The runtime engine only knows this about ARM and RISC-V.
    target_compile_definitions(vmlib PRIVATE WASM_UINT64_IS_ATOMIC=0)
endif()
