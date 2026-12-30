/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_LOCAL_HOST_H
#define OCRE_LOCAL_HOST_H

#include <stdbool.h>
#include <string.h>
#include <strings.h>

/** The longest name that ocre_is_local_host() accepts, with a zero after it */
#define OCRE_LOCAL_HOST_SIZE sizeof("127.255.255.255")

/**
 * @brief Check if a name or an address is this computer
 *
 * Nobody else can read what goes there, so it does not need encryption. This is the only place with this rule, for the
 * registries and for the remote control. It is only true for "localhost", for ::1, and for the addresses from
 * 127.0.0.0 to 127.255.255.255. Another name can also begin with "127.", and belong to somebody else.
 *
 * @param host The name or the address, without a port, and without the brackets of IPv6
 */
static inline bool ocre_is_local_host(const char *host)
{
	int numbers = 0;

	if (!strcasecmp(host, "localhost") || !strcmp(host, "::1")) {
		return true;
	}

	if (strncmp(host, "127.", strlen("127."))) {
		return false;
	}

	/* Four numbers up to 255, as inet_pton() reads them. Some systems read 0177.1 as an address too. */

	for (;; host++) {
		const size_t len = strspn(host, "0123456789");
		unsigned int number = 0;

		if (!len || len > 3 || (len > 1 && *host == '0')) {
			return false;
		}

		for (size_t i = 0; i < len; i++) {
			number = number * 10 + (unsigned int)(host[i] - '0');
		}

		host += len;
		numbers++;

		if (number > 255 || numbers > 4 || (*host && *host != '.')) {
			return false;
		}

		if (!*host) {
			return numbers == 4;
		}
	}
}

#endif /* OCRE_LOCAL_HOST_H */
