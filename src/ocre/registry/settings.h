/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_REGISTRY_SETTINGS_H
#define OCRE_REGISTRY_SETTINGS_H

#include <stdbool.h>

struct ocre_error;

/**
 * @file
 * @brief What the user has written about a registry in the file `registries`
 *
 * The format is described in docs/using/Images.md. The file is read for each download.
 */

/** The settings of one registry. Everything is empty if there are none. */
struct ocre_registry_settings {
	char *certificates; /**< In the PEM format, or NULL */
	char *mirror;	    /**< Its host, and maybe a path, or NULL */
	bool plain_http;
};

/**
 * @brief Read the settings of a registry
 *
 * @param config_dir The directory with the file. It does not have to exist.
 * @param host The registry, as in the name of an image
 * @param[out] settings Should be cleared with ocre_registry_settings_clear(), even on failure
 * @param error Why it failed, also if a line for another registry is not valid. Can be NULL.
 *
 * @return 0 on success, negative on failure
 */
int ocre_registry_settings_read(const char *config_dir, const char *host, struct ocre_registry_settings *settings,
				struct ocre_error *error);

/** @brief Free the memory of the settings */
void ocre_registry_settings_clear(struct ocre_registry_settings *settings);

#endif /* OCRE_REGISTRY_SETTINGS_H */
