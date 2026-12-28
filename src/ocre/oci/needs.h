/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OCI_NEEDS_H
#define OCRE_OCI_NEEDS_H

#include <stdbool.h>
#include <stdint.h>

struct ocre_error;

/**
 * @file
 * @brief What an image needs from who creates the container: the labels org.project-ocre.need.NAME=VALUE
 */

/** Needs of one image */
#define OCRE_OCI_MAX_NEEDS     32

/** Bytes in the value of a need */
#define OCRE_OCI_MAX_NEED_SIZE 256

/** What an image can need */
enum ocre_oci_need_kind {
	OCRE_OCI_NEED_MOUNT,	  /**< A virtual file: subject is its path, and it has a protocol */
	OCRE_OCI_NEED_ENV,	  /**< An environment variable */
	OCRE_OCI_NEED_CAPABILITY, /**< A capability */
	OCRE_OCI_NEED_MEMORY,	  /**< Memory: size has the bytes */
	OCRE_OCI_NEED_OCRE,	  /**< The oldest version of Ocre, such as 0.9.0 */
	OCRE_OCI_NEED_OTHER,	  /**< This version does not know it: key has its name */
};

/** One need */
struct ocre_oci_need {
	enum ocre_oci_need_kind kind;
	bool optional;
	bool known;	  /**< false if only a newer Ocre can understand the kind, the protocol or one of the words */
	uint64_t size;	  /**< Only for memory */
	const char *name; /**< Only to talk about it */
	const char *subject;  /**< The path, or what is after the first '=' */
	const char *key;      /**< What is before the first '=', such as "env". For a mount, it is the path */
	const char *protocol; /**< NULL if it is not a mount. With a dot, it is one of an application */
	const char *about;    /**< Text of the author for the user. NULL if there is none */
	const char **words;   /**< The words of the protocol, ending with NULL */
};

/**
 * @brief Read a need. The grammar is the one of the option -D: a '\' takes away the meaning of the next character.
 *
 * @param name The part of the label after "org.project-ocre.need."
 * @param value The value of the label
 * @param need Where to store the result. Free it with ocre_oci_need_free(), but not after a failure.
 * @param error Why it is not valid. Can be NULL.
 *
 * @return 0 on success, 1 if the value is empty, which removes the need of the image below, negative on failure
 */
int ocre_oci_need_parse(const char *name, const char *value, struct ocre_oci_need *need, struct ocre_error *error);

/** @brief Free the memory of a need */
void ocre_oci_need_free(struct ocre_oci_need *need);

#endif /* OCRE_OCI_NEEDS_H */
