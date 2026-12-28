/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_FIRMWARE_PRELOAD_H
#define OCRE_FIRMWARE_PRELOAD_H

#include <stddef.h>

/** An image that is a part of the firmware */
struct ocre_firmware_image {
	const char *name; /**< As in the working directory */
	const unsigned char *data;
	size_t size; /**< In bytes */
};

/** The last one has no name. They are in images.c, which is created by build.sh. */
extern const struct ocre_firmware_image ocre_firmware_images[];

/**
 * @brief Create the working directory, with the images that are not there yet
 *
 * @return Non-zero on failure, after showing a message
 */
int ocre_firmware_preload(const char *working_directory);

#endif /* OCRE_FIRMWARE_PRELOAD_H */
