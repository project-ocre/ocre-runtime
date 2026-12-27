/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_PEER_H
#define OCRE_PLATFORM_PEER_H

#include <ocre/error.h>

/**
 * @brief Check who is at the other end of a local socket, before it gets our files
 *
 * Any user can create a socket, for example in /tmp. So this only trusts our own user and root and, if system_path is
 * set, also the user that owns the directory of the socket, if others cannot write there.
 *
 * @param socket The socket, which is connected
 * @param system_path Path of the socket, if only root can create its directory. Otherwise NULL.
 * @param error Why it cannot be trusted. Check ocre_error_set().
 *
 * @return 0 if it can be trusted. Otherwise negative.
 */
int ocre_platform_check_peer(int socket, const char *system_path, struct ocre_error *error);

/**
 * @brief Get who can use a local socket, after the permission to connect to it was denied
 *
 * @return A sentence for the user, to be freed by the caller. NULL if this is not known.
 */
char *ocre_platform_explain_access(const char *path);

#endif /* OCRE_PLATFORM_PEER_H */
