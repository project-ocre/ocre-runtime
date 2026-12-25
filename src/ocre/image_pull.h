/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef IMAGE_PULL_H
#define IMAGE_PULL_H

/**
 * Download an image. Check ocre_context_pull_image()
 *
 * @param workdir The working directory
 */
int ocre_image_pull(const char *workdir, const char *url, const char *name, int messages_fd);

#endif /* IMAGE_PULL_H */
