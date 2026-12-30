/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CONFIG_DIRECTORY_H
#define CONFIG_DIRECTORY_H

#include <ocre/platform/config.h>

/**
 * @brief Get the directory with the settings of the registries and the trusted keys
 *
 * @param workdir The working directory of the context. A board has no other place for the configuration.
 */
static inline const char *ocre_util_get_config_directory(const char *workdir)
{
#ifdef CONFIG_OCRE_CONFIG_DIRECTORY
	(void)workdir;

	return CONFIG_OCRE_CONFIG_DIRECTORY;
#else
	return workdir;
#endif
}

#endif /* CONFIG_DIRECTORY_H */
