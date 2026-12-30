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
 * @return The file or directory. Its path is the real one, without links. NULL if there is none or if there are too
 * many links, with ENOENT in errno, or if there is not enough memory, with ENOMEM. The root directory is not in the
 * table.
 */
const struct ocre_oci_file *ocre_oci_files_find(const struct ocre_oci_files *files, const char *path);

/**
 * @brief Read the names in a layer that is stored
 *
 * @param files The table, with the layers below
 * @param path The tar file
 * @param layer The number of this layer, which its files get
 * @param error Why it failed. Can be NULL.
 *
 * @return 0 on success, negative on failure. Then the table can only be freed.
 */
int ocre_oci_files_read(struct ocre_oci_files *files, const char *path, unsigned int layer, struct ocre_error *error);

/**
 * @brief Add the directories that no layer has, but that are in the path of a file
 *
 * To be called after the last layer. ocre_oci_files_get_child() needs this.
 *
 * @return 0 on success, negative on failure, for example if this makes too many entries
 */
int ocre_oci_files_complete(struct ocre_oci_files *files, struct ocre_error *error);

/**
 * @brief List a directory
 *
 * @param files The table, after ocre_oci_files_complete()
 * @param directory The path in the table, or an empty text for the root directory
 * @param index 0 for the first entry
 *
 * @return The name, which is there until the table changes, or NULL after the last one
 */
const char *ocre_oci_files_get_child(const struct ocre_oci_files *files, const char *directory, unsigned int index);

/** @brief Free the memory of a table */
void ocre_oci_files_free(struct ocre_oci_files *files);

#endif /* OCRE_OCI_FILES_H */
