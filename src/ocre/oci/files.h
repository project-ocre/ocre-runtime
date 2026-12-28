/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OCI_FILES_H
#define OCRE_OCI_FILES_H

#include <stddef.h>
#include <stdint.h>

#include <ocre/platform/config.h>

struct ocre_error;

/**
 * @file
 * @brief The table of the files in an image, made from the headers of its tar files
 *
 * A name is only a text here. Nothing of the image becomes a file of the host, so links, "..", and strange names cannot
 * reach anything.
 */

/** Bytes of a path in an image, and of the target of a link, without the zero at the end */
#define OCRE_OCI_MAX_PATH_SIZE 1024

/** What an entry of a tar file is */
enum ocre_oci_file_type {
	OCRE_OCI_FILE,
	OCRE_OCI_DIRECTORY,
	OCRE_OCI_LINK,	    /**< A symbolic link */
	OCRE_OCI_HARD_LINK, /**< Only for ocre_oci_files_add(). In the table, it is a second OCRE_OCI_FILE */
};

/** A file of the image */
struct ocre_oci_file {
	char *path; /**< Without a '/' at the start and at the end */
	char *link; /**< Where a symbolic link points to, as it is in the image. Otherwise NULL */
	enum ocre_oci_file_type type;
	unsigned int layer; /**< In which layer the content is */
	unsigned int added; /**< Which layer has added this name */
	uint64_t offset;    /**< Where the content begins in the tar file of the layer */
	uint64_t size;
};

/** The table */
struct ocre_oci_files {
	size_t count;
	struct ocre_oci_file *files;
	size_t entries;	 /**< How many were added, also if another layer has replaced them. At most
			  * CONFIG_OCRE_IMAGE_MAX_FILES */
	size_t capacity; /**< Room in the array */
};

/**
 * @brief Add an entry of a tar file
 *
 * The layers have to be added in their order, because the last one wins. A name that begins with ".wh." removes files
 * of the layers below.
 *
 * @param files The table. Set it to zero before the first call.
 * @param entry The entry, with the path and the link as they are in the tar file. added is not used.
 * @param error Why the entry is not valid. Can be NULL.
 *
 * @return 0 on success, negative on failure. Then the table can only be freed.
 */
int ocre_oci_files_add(struct ocre_oci_files *files, const struct ocre_oci_file *entry, struct ocre_error *error);

/**
 * @brief Look for a file, and follow the links
 *
 * @param files The table
 * @param path The path. ".." never leaves the root directory of the image.
 *
 * @return The file or directory, or NULL if there is none, if there are too many links, or if there is not enough
 * memory. The root directory is not in the table.
 */
const struct ocre_oci_file *ocre_oci_files_find(const struct ocre_oci_files *files, const char *path);

/** @brief Free the memory of a table */
void ocre_oci_files_free(struct ocre_oci_files *files);

#endif /* OCRE_OCI_FILES_H */
