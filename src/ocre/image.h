/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef IMAGE_H
#define IMAGE_H

struct ocre_image;

/**
 * List the images. Check ocre_context_get_images()
 *
 * @param workdir The working directory
 */
int ocre_image_list(const char *workdir, const char *name, void (*callback)(void *arg, const struct ocre_image *image),
		    void *arg);

/**
 * Remove an image. The caller must make sure that no container uses it.
 *
 * @param workdir The working directory
 * @param name The name of the image
 * @return 0 on success, -1 on error, also if there is no such image
 */
int ocre_image_remove(const char *workdir, const char *name);

#endif /* IMAGE_H */
