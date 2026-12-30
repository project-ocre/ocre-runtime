/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OCI_INFO_H
#define OCRE_OCI_INFO_H

#include <stddef.h>
#include <stdint.h>

/**
 * @file
 * @brief What Ocre needs from the documents of an image, after they were checked
 *
 * It is stored in the file `info` of the image, so nothing has to read JSON again. The format is the one of the
 * settings of a container: NAME=VALUE with a zero at the end, and a list has one of them for each value.
 */

/** The settings of an image that is here. A text is NULL if the image does not say it, and a list if it is empty. */
struct ocre_oci_info {
	char *platform;		 /**< Such as "wasip1/wasm" */
	char *created;		 /**< As the image says it */
	char *runtime;		 /**< The label org.project-ocre.runtime */
	char *aot;		 /**< The label org.project-ocre.aot */
	char *workdir;		 /**< Where the program starts */
	char *program;		 /**< Path of the program, without a '/' at the start. NULL for an artifact */
	char *program_layer;	 /**< The layer where it is: 64 hexadecimal digits */
	uint64_t program_offset; /**< Where it begins in the tar file of the layer */
	uint64_t program_size;
	uint64_t size;	 /**< Bytes of all the layers, as they are stored */
	uint64_t others; /**< How many files, directories and links it has, without the program and what is above it */
	char **layers;	 /**< 64 hexadecimal digits for each, from the lowest one */
	char **compressed; /**< Files in the directory of the layers with them as they came, such as HEX.gz */
	char **entrypoint;
	char **command;
	char **environment;
	char **volumes;
	char **ports;
	char **needs;  /**< NAME=TEXT, with the text of the label */
	char **labels; /**< NAME=VALUE of all the other labels */
};

/**
 * @brief Make the content of the file
 *
 * @param info The settings
 * @param[out] len How many bytes it has
 *
 * @return The content, to be freed by the caller, or NULL if there is no memory
 */
char *ocre_oci_info_encode(const struct ocre_oci_info *info, size_t *len);

/**
 * @brief Read the content of the file
 *
 * A newer version of Ocre could have written it, so names that are not known are left out.
 *
 * @param data The content
 * @param len How many bytes it has
 * @param[out] info Should be cleared with ocre_oci_info_clear(), even on failure
 *
 * @return 0 on success, -1 on error, with errno. If it is damaged, or if it does not say where the program is, errno is
 * EINVAL.
 */
int ocre_oci_info_decode(const char *data, size_t len, struct ocre_oci_info *info);

/** @brief Free the memory of the settings, and set them to zero */
void ocre_oci_info_clear(struct ocre_oci_info *info);

#endif /* OCRE_OCI_INFO_H */
