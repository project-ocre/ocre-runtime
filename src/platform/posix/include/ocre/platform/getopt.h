/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_GETOPT_H
#define OCRE_PLATFORM_GETOPT_H

#include <getopt.h>

/**
 * @file
 * @brief What the last getopt() of this thread has found
 */

/**
 * @brief Get the values of optind, optarg and optopt
 *
 * Each program has its own ones, also on NuttX.
 */
static inline void ocre_platform_getopt_get(int *index, const char **value, int *unknown)
{
	*index = optind;
	*value = optarg;
	*unknown = optopt;
}

#endif /* OCRE_PLATFORM_GETOPT_H */
