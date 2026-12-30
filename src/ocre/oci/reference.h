/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OCI_REFERENCE_H
#define OCRE_OCI_REFERENCE_H

#include <stdbool.h>

struct ocre_error;

/** The name of an image: [HOST[:PORT]/]PATH[:TAG][\@DIGEST] */
struct ocre_oci_reference {
	const char *host;   /**< The registry, with its port. NULL for a name that only this computer knows */
	const char *path;   /**< Such as user/hello */
	const char *tag;    /**< "latest" if the name has no tag and no digest. NULL if it has only a digest */
	const char *digest; /**< With "sha256:" at the start, or NULL */
	char *block;	    /**< The memory of the others */
};

/**
 * @brief Read the name of an image
 *
 * The first part is a registry if it has a '.' or a ':', as in Docker. There is no default registry.
 *
 * @param text The name
 * @param reference Where to store the result. Free it with ocre_oci_reference_free(), but not after a failure.
 * @param error Why it is not valid. Can be NULL.
 *
 * @return 0 on success, negative on failure
 */
int ocre_oci_reference_parse(const char *text, struct ocre_oci_reference *reference, struct ocre_error *error);

/**
 * @brief Get the complete name of an image: with its tag, as it is stored
 *
 * @param text The name. It cannot have a digest.
 * @param error Why it is not valid. Can be NULL.
 *
 * @return The name, to be freed by the caller, or NULL on failure
 */
char *ocre_oci_reference_get_name(const char *text, struct ocre_error *error);

/**
 * @brief Check if this can be the start of a full name: a registry, and maybe a part of the path
 *
 * For example, `ghcr.io` and `localhost:5000/hub`. A '/' at the end is not allowed.
 */
bool ocre_oci_reference_is_start(const char *text);

/** @brief Free the memory of a name */
void ocre_oci_reference_free(struct ocre_oci_reference *reference);

#endif /* OCRE_OCI_REFERENCE_H */
