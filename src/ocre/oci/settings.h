/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OCI_SETTINGS_H
#define OCRE_OCI_SETTINGS_H

/**
 * @file
 * @brief What a container gets from the settings of its image, and from whoever creates it
 */

struct ocre_error;
struct ocre_oci_info;

/**
 * @brief Make the arguments of a container
 *
 * As in Docker: the arguments of the user replace CMD, and come after ENTRYPOINT.
 *
 * If an image only has CMD, the arguments of the user replace the program too. With another entrypoint, CMD is not
 * used, because it is for the program of the image.
 *
 * @param info The settings of the image
 * @param image Name of the image. An artifact has no settings, and this gives the name of its program.
 * @param entrypoint The program that the user gives instead of ENTRYPOINT. With an empty text, there is no ENTRYPOINT.
 * NULL for the one of the image.
 * @param arguments What the user gives, ending with NULL. Can be NULL or empty: then CMD is used.
 * @param error Why it failed. Can be NULL.
 *
 * @return All the arguments, with the name of the program as the first one. Free them with
 * ocre_util_string_array_free(). NULL on failure.
 */
char **ocre_oci_arguments(const struct ocre_oci_info *info, const char *image, const char *entrypoint,
			  const char *const *arguments, struct ocre_error *error);

/**
 * @brief Make the environment of a container
 *
 * A variable of the user replaces the one of the image with the same name. If a name is there more than once, the last
 * one counts.
 *
 * @param info The settings of the image
 * @param environment What the user gives, as NAME=VALUE, ending with NULL. Can be NULL. Only a NAME removes the
 * variable.
 * @param error Why it failed. Can be NULL.
 *
 * @return The variables. Free them with ocre_util_string_array_free(). NULL on failure.
 */
char **ocre_oci_environment(const struct ocre_oci_info *info, const char *const *environment, struct ocre_error *error);

#endif /* OCRE_OCI_SETTINGS_H */
