/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file
 * @brief The driver of Infineon includes this file with CONFIG_AIROC_WIFI_CUSTOM. It has the parameters of the radio.
 */

#ifndef WIFI_NVRAM_IMAGE_DATA_H
#define WIFI_NVRAM_IMAGE_DATA_H

#include <zephyr/toolchain.h>

/** For the array in wifi_nvram_43439.h, which comes from cyw43-driver */
#ifndef CYW43_RESOURCE_ATTRIBUTE
#define CYW43_RESOURCE_ATTRIBUTE __aligned(4)
#endif
#include <wifi_nvram_43439.h>

/** The name that the driver of Infineon expects for this array */
#define wifi_nvram_image wifi_nvram_4343

#endif /* WIFI_NVRAM_IMAGE_DATA_H */
