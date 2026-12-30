/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_GETOPT_H
#define OCRE_PLATFORM_GETOPT_H

#include <zephyr/sys/sys_getopt.h>

/**
 * @file
 * @brief What the last getopt() of this thread has found
 */

/**
 * @brief Get the values of optind, optarg and optopt
 *
 * All the shells share the global variables, but each one has its own state.
 */
static inline void ocre_platform_getopt_get(int *index, const char **value, int *unknown)
{
	const struct sys_getopt_state *state = sys_getopt_state_get();

	*index = state->optind;
	*value = state->optarg;
	*unknown = state->optopt;
}

#endif /* OCRE_PLATFORM_GETOPT_H */
