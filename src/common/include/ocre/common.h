/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_COMMON_H
#define OCRE_COMMON_H

/**
 * @brief Build configuration of the Ocre Library
 * @headerfile ocre.h <ocre/ocre.h>
 *
 * There should be only one instance of this structure in the program. And it must be in constant read-only memory.
 * It is set at build-time and should only be read-only to the user.
 */
struct ocre_config {
	const char *version;	/**< Version of the Ocre Library */
	const char *commit_id;	/**< Commit ID of the build tree */
	const char *build_info; /**< Host build information */
	const char *build_date; /**< Build date */
};

/**
 * @brief The instance of configuration of the Ocre Library is constant and compiled-in.
 */
extern const struct ocre_config ocre_build_configuration;

/**
 * @brief Check if the name of a container or a volume is valid
 * @memberof ocre_context
 *
 * A valid name must not be NULL, empty, or start with a dot '.' or a hyphen '-'. It can only contain lowercase letters
 * (a to z), digits, dots, underscores, and hyphens. The names of images have other rules.
 *
 * @param id A pointer to the name to check
 *
 * @return Zero if invalid, 1 if valid
 */
int ocre_is_valid_name(const char *id);

/**
 * @brief Check if a mount is valid
 * @memberof ocre_context
 *
 * A valid mount is "<source>:<destination>" or "<source>:<destination>:ro". The source is an absolute path or the name
 * of a volume, which follows the rules of ocre_is_valid_name(). The destination is an absolute path without
 * ':', but not "/".
 *
 * @param mount The mount to check. Must not be NULL.
 *
 * @return NULL if it is valid, or a constant string that says what is wrong
 */
const char *ocre_check_mount(const char *mount);

/**
 * @brief Check if a device has the right form
 * @memberof ocre_context
 *
 * The form is "PATH=DRIVER[,OPTION[=VALUE]]...", where the path is absolute. This does not check if the driver exists
 * or accepts the options, because only the program that runs the containers knows that.
 *
 * @param device The device to check. Must not be NULL.
 *
 * @return NULL if it is valid, or a constant string that says what is wrong
 */
const char *ocre_check_device(const char *device);

#endif /* OCRE_COMMON_H */
