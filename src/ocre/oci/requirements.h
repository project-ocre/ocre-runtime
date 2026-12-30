/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OCI_REQUIREMENTS_H
#define OCRE_OCI_REQUIREMENTS_H

#include <stddef.h>
#include <stdint.h>

/**
 * @file
 * @brief Compare what an image needs with what a new container gets
 *
 * docs/containers/ImageFormat.md has the rules, and docs/using/Images.md the messages.
 */

struct ocre_error;
struct ocre_oci_files;
struct ocre_oci_need;

/** What the user gives to a container. Each list ends with NULL, and can be NULL. */
struct ocre_oci_given {
	const char *image;	    /**< Its name, for the example of a command */
	const char *const *devices; /**< As the runtime engine gets them, also for the mounts */
	const char *const *capabilities;
	const char *const *environment;	    /**< With the variables of the image */
	const char *const *no_needs;	    /**< The names of the needs that are switched off, or "all" */
	const char *const *volumes;	    /**< The ones of the image */
	const struct ocre_oci_files *files; /**< The ones of the image, which are read-only. Can be NULL */
	size_t program_size;		    /**< Bytes of the program, which needs memory too */
};

/** What ocre_oci_requirements_check() finds out */
struct ocre_oci_requirements {
	struct ocre_oci_need *needs; /**< The ones to compare with the drivers, after these are mounted */
	size_t count;
	char **devices;	 /**< What Ocre mounts by itself, as for the option -D. It ends with NULL. */
	char **warnings; /**< For the user. It ends with NULL. */
};

/**
 * @brief Check everything that can be known before anything is mounted
 *
 * @param needs The ones of the image: NAME=TEXT, with the text of the label, ending with NULL
 * @param given What the user gives
 * @param[out] requirements Should be cleared with ocre_oci_requirements_clear(), even on failure
 * @param error All that is missing, with an example of a command. Can be NULL.
 *
 * @return 0 if the container can be created, -1 if not
 */
int ocre_oci_requirements_check(const char *const *needs, const struct ocre_oci_given *given,
				struct ocre_oci_requirements *requirements, struct ocre_error *error);

/** @brief Free the memory, and set everything to zero */
void ocre_oci_requirements_clear(struct ocre_oci_requirements *requirements);

#endif /* OCRE_OCI_REQUIREMENTS_H */
