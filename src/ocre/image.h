/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef IMAGE_H
#define IMAGE_H

/**
 * Remove an image. The caller must make sure that no container uses it.
 *
 * @param workdir The working directory
 * @param name The name of the image
 * @return 0 on success, -1 on error, also if there is no such image
 */
int ocre_image_remove(const char *workdir, const char *name);

#endif /* IMAGE_H */
