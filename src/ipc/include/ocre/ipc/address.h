/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_IPC_ADDRESS_H
#define OCRE_IPC_ADDRESS_H

#include <netdb.h>
#include <stdbool.h>

#include <ocre/error.h>

/** The port if the address has none. IANA has not given it to anybody. */
#define OCRE_IPC_DEFAULT_PORT "7376"

/** Where the daemon listens */
struct ocre_ipc_address {
	const char *path; /**< Of a local socket. It is a part of the text. NULL if this is a TCP address. */
	char host[256];	  /**< A name or an address, without the brackets of IPv6 */
	char port[6];
};

/**
 * @brief Read an address: unix://PATH, tcp://HOST:PORT, tcp://[IPV6]:PORT, or only the path of a local socket
 *
 * @param text It must be there for as long as the address is used
 * @param error Why it is not valid. Check ocre_error_set().
 *
 * @return 0 on success
 */
int ocre_ipc_address_parse(const char *text, struct ocre_ipc_address *address, struct ocre_error *error);

/**
 * @brief Check if nobody else can listen to what goes to this TCP address, because it does not leave the system
 *
 * This is only true for 127.0.0.1 and ::1. The meaning of a name can change.
 */
bool ocre_ipc_address_is_loopback(const struct ocre_ipc_address *address);

/**
 * @brief Find the addresses of the host of a TCP address
 *
 * @param flags The ones of getaddrinfo()
 * @param error Why it failed. Check ocre_error_set().
 *
 * @return The list, for freeaddrinfo(). NULL on failure.
 */
struct addrinfo *ocre_ipc_address_resolve(const struct ocre_ipc_address *address, int flags, struct ocre_error *error);

#endif /* OCRE_IPC_ADDRESS_H */
