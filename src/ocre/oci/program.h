/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OCI_PROGRAM_H
#define OCRE_OCI_PROGRAM_H

#include <stdint.h>

/**
 * @file
 * @brief Finds the program of an image, or another one that the user wants to run
 */

struct ocre_error;
struct ocre_oci_files;
struct ocre_oci_file;

/**
 * @brief Get the path of a program in the image
 *
 * @param workdir Where a relative path begins. Can be NULL.
 * @param word The first word of the command
 * @param error Why it is not valid. Can be NULL.
 *
 * @return The path without a '/' at the start, to be freed by the caller, or NULL on failure
 */
char *ocre_oci_program_get_path(const char *workdir, const char *word, struct ocre_error *error);

/**
 * @brief Find a program in the table of the files. If there is none, the message has the path of another one.
 *
 * @return The file, or NULL on failure
 */
const struct ocre_oci_file *ocre_oci_program_find(const struct ocre_oci_files *files, const char *path,
						  struct ocre_error *error);

/**
 * @brief Check that a file is a program for the platform of the image
 *
 * @param layer_path The tar file where it is, or the file itself for an artifact
 * @param offset Where it begins there
 * @param size Its size
 * @param path Its path in the image, for the message
 * @param platform The platform of the image. What another runtime engine runs can be anything but empty.
 * @param error Why it cannot run. Can be NULL.
 *
 * @return 0 on success, -1 on failure
 */
int ocre_oci_program_read(const char *layer_path, uint64_t offset, uint64_t size, const char *path,
			  const char *platform, struct ocre_error *error);

#endif /* OCRE_OCI_PROGRAM_H */
