/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef IMAGE_DOWNLOAD_H
#define IMAGE_DOWNLOAD_H

struct ocre_error;
struct ocre_oci_load;

/**
 * @brief Download a file with images
 *
 * @param[in,out] load Gets the file. If this fails, it is destroyed, and NULL. After this, only ocre_oci_load_finish()
 * is missing.
 * @param url Where to download it from
 * @param messages_fd For the progress, if it is a terminal. Only on Linux
 * @param error Why it failed. Can be NULL.
 *
 * @return 0 on success, -1 on failure
 */
int ocre_image_download(struct ocre_oci_load **load, const char *url, int messages_fd, struct ocre_error *error);

#endif /* IMAGE_DOWNLOAD_H */
