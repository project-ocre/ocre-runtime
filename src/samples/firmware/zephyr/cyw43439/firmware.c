/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The firmware for the CYW43439, in the form that the driver of Infineon wants with CONFIG_AIROC_WIFI_CUSTOM */

#include <zephyr/toolchain.h>

#include <resources.h>
#include <clm_resources.h>

#define CYW43_RESOURCE_ATTRIBUTE __aligned(4)
#include <w43439A0_7_95_49_00_combined.h>

const resource_hnd_t wifi_firmware_image = {
	.location = RESOURCE_IN_MEMORY,
	.size = sizeof(cyw43_chipset_firmware_blob),
	.val.mem.data = (const char *)cyw43_chipset_firmware_blob,
};

/* The limits of the radio in each country */
const resource_hnd_t wifi_firmware_clm_blob = {
	.location = RESOURCE_IN_MEMORY,
	.size = sizeof(cyw43_chipset_clm_blob),
	.val.mem.data = (const char *)cyw43_chipset_clm_blob,
};
