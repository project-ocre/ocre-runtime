/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CONTAINER_FILES_H
#define CONTAINER_FILES_H

/**
 * @file
 * @brief The files of the image in a container
 *
 * They stay in the tar files of the layers. The driver "image" reads them there. Only what the container can change is
 * copied: the files of a new volume, and the ones in its own root directory.
 */

struct ocre_error;
struct ocre_oci_files;
struct ocre_oci_info;
struct ocre_vfs_image;

/** The files of an image that is open */
struct ocre_image_files;

/**
 * @brief Read the names of all the files of an image
 *
 * @param images_dir The directory of the images
 * @param info The image
 * @param error Why it failed. Can be NULL.
 *
 * @return The files, to be freed with ocre_container_files_close(), or NULL on failure
 */
struct ocre_image_files *ocre_container_files_open(const char *images_dir, const struct ocre_oci_info *info,
						   struct ocre_error *error);

/** @brief Free the memory. NULL does nothing. */
void ocre_container_files_close(struct ocre_image_files *files);

/** @brief Get the names. NULL if files is NULL. */
const struct ocre_oci_files *ocre_container_files_get_table(const struct ocre_image_files *files);

/** @brief Get what the driver needs. It is there until the files are closed. NULL if files is NULL. */
const struct ocre_vfs_image *ocre_container_files_get_image(const struct ocre_image_files *files);

/**
 * @brief Copy what is in a directory of the image into a directory of the host
 *
 * A link becomes a copy of the file or directory where it leads.
 *
 * @param files The files. NULL is an image without files.
 * @param path The directory in the image. If it is something else, or if there is none, nothing is copied.
 * @param target The directory of the host. It must exist, and nobody else can use it yet.
 * @param error Why it failed. Can be NULL. A part can be there then.
 *
 * @return 0 on success, -1 on failure
 */
int ocre_container_files_copy(const struct ocre_image_files *files, const char *path, const char *target,
			      struct ocre_error *error);

#endif /* CONTAINER_FILES_H */
