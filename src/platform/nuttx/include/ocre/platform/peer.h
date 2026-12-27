/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_PEER_H
#define OCRE_PLATFORM_PEER_H

#include <stddef.h>

#include <ocre/error.h>

/* NuttX has no users here, so there is nothing to check. Check the other file with this name. */

static inline int ocre_platform_check_peer(int socket, const char *system_path, struct ocre_error *error)
{
	(void)socket;
	(void)system_path;
	(void)error;

	return 0;
}

static inline char *ocre_platform_explain_access(const char *path)
{
	(void)path;

	return NULL;
}

#endif /* OCRE_PLATFORM_PEER_H */
