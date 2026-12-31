# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/var/lib/ocre/images)
file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/var/lib/ocre/containers)

# The script that makes and stores images. It is in the submodule ocre-sdk.
set(OCRE_IMAGE_TOOL "${CMAKE_CURRENT_LIST_DIR}/../ocre-sdk/tools/ocre-image" CACHE FILEPATH "The script ocre-image")

# The images of the demo are available as targets, but only the demo depends on them
set(OCRE_SDK_IMAGES ${OCRE_SDK_PRELOADED_IMAGES} ${OCRE_DEMO_IMAGES})
list(REMOVE_DUPLICATES OCRE_SDK_IMAGES)

foreach(image IN ITEMS ${OCRE_SDK_IMAGES} ${OCRE_PRELOADED_IMAGES})
    if(image MATCHES "\\.wasm$")
        cmake_path(GET image STEM name)
        message(FATAL_ERROR "'${image}' is not an image. For an example of ocre-sdk, use only its name in "
            "OCRE_SDK_PRELOADED_IMAGES: ${name}. For a file, make an image and add it to OCRE_PRELOADED_IMAGES: "
            "${OCRE_IMAGE_TOOL} build -t ${name} -o ${name}.tar ${image}")
    endif()
endforeach()

# Without preloaded images, nothing needs Python, except the demo when somebody builds it
if(OCRE_SDK_PRELOADED_IMAGES OR OCRE_PRELOADED_IMAGES)
    find_package(Python3 3.12 REQUIRED COMPONENTS Interpreter)

    if(NOT EXISTS ${OCRE_IMAGE_TOOL})
        message(FATAL_ERROR "${OCRE_IMAGE_TOOL} is missing. Get it with: git submodule update --init ocre-sdk")
    endif()
else()
    find_package(Python3 3.12 QUIET COMPONENTS Interpreter)
endif()

if(NOT Python3_FOUND)
    set(Python3_EXECUTABLE python3)
endif()

if(OCRE_SDK_IMAGES)
    include(ExternalProject)
    ExternalProject_Add(
        OcreSampleContainers
        EXCLUDE_FROM_ALL TRUE
        SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/../ocre-sdk"
        DOWNLOAD_COMMAND "" # the submodule is only necessary to build the images
        PREFIX "${CMAKE_CURRENT_BINARY_DIR}/OcreSampleContainers"
        BUILD_COMMAND cmake --build . -- ${OCRE_SDK_IMAGES}
        BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/OcreSampleContainers/build"
        BUILD_ALWAYS TRUE
        INSTALL_COMMAND ""
        CMAKE_ARGS "-DWAMR_ROOT:STRING=${CMAKE_CURRENT_LIST_DIR}/../wasm-micro-runtime"
    )
endif()

# An image for each program of the SDK, with the same name
foreach(image IN ITEMS ${OCRE_SDK_IMAGES})
    add_custom_target(ocre_image_${image}
        COMMAND ${Python3_EXECUTABLE} ${OCRE_IMAGE_TOOL} build -t ${image}
            --output-storage ${CMAKE_CURRENT_BINARY_DIR}/var/lib/ocre/images
            ${CMAKE_CURRENT_BINARY_DIR}/OcreSampleContainers/build/dist/${image}.wasm
        DEPENDS OcreSampleContainers
        VERBATIM
    )
endforeach()

foreach(image IN ITEMS ${OCRE_SDK_PRELOADED_IMAGES})
    message(STATUS "Adding sdk sample '${image}' to preloaded images")
    list(APPEND OCRE_IMAGES ocre_image_${image})
endforeach()

# The files of the user
foreach(file IN ITEMS ${OCRE_PRELOADED_IMAGES})
    message(STATUS "Adding user provided '${file}' to preloaded images")
endforeach()

if(OCRE_PRELOADED_IMAGES)
    add_custom_target(ocre_preloaded_images
        COMMAND ${Python3_EXECUTABLE} ${OCRE_IMAGE_TOOL} store
            ${CMAKE_CURRENT_BINARY_DIR}/var/lib/ocre/images ${OCRE_PRELOADED_IMAGES}
        VERBATIM
    )
    list(APPEND OCRE_IMAGES ocre_preloaded_images)
endif()
