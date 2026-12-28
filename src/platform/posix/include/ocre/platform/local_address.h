/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_LOCAL_ADDRESS_H
#define OCRE_PLATFORM_LOCAL_ADDRESS_H

#include <sys/un.h>

/**
 * @brief Set the address of a local socket
 *
 * @return 0 on success, negative if the path is empty or does not fit in the address
 */
int ocre_platform_local_address(const char *path, struct sockaddr_un *address);

#endif /* OCRE_PLATFORM_LOCAL_ADDRESS_H */
