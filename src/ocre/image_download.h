/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef IMAGE_DOWNLOAD_H
#define IMAGE_DOWNLOAD_H

struct ocre_error;
struct ocre_image_options;
struct ocre_oci_load;

/**
 * @brief Download a file with images
 *
 * If a signal ends the process, no unfinished files stay in the working directory.
 *
 * @param workdir The working directory
 * @param name The name of the image. Check ocre_image_load().
 * @param options Check ocre_image_load(). Can be NULL.
 * @param url Where to download it from
 * @param messages_fd For the progress, if it is a terminal. Only on Linux
 * @param error Why it failed. Can be NULL.
 *
 * @return The images, or NULL on failure. Only ocre_oci_load_finish() is missing. To be destroyed with
 * ocre_oci_load_destroy().
 */
struct ocre_oci_load *ocre_image_download(const char *workdir, const char *name,
					  const struct ocre_image_options *options, const char *url, int messages_fd,
					  struct ocre_error *error);

#endif /* IMAGE_DOWNLOAD_H */
