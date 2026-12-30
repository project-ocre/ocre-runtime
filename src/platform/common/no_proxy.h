/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_COMMON_NO_PROXY_H
#define OCRE_PLATFORM_COMMON_NO_PROXY_H

/**
 * @file
 * @brief The servers that do not need a proxy, from the environment variable "no_proxy"
 *
 * The functions are static, as the ones of proxy.h. On Linux, this is only to explain an error with an older libcurl.
 */

#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <strings.h>

/** Find the name of the server in a URL that has one. Returns its length. Brackets are not a part of it. */
static size_t find_host(const char *url, const char **host)
{
	const char *start = strstr(url, "://") + strlen("://");
	size_t len = strcspn(start, "/?#");

	/* There can be a user and a password before it */

	for (const char *at; (at = memchr(start, '@', len));) {
		len -= at + 1 - start;
		start = at + 1;
	}

	const bool brackets = *start == '[';

	*host = start + (brackets ? 1 : 0);

	return strcspn(*host, brackets ? "]/?#" : ":/?#");
}

/** Check if a server is in the list of "no_proxy", which has names, separated by commas */
static bool is_excluded(const char *list, const char *host, size_t host_len)
{
	/* The end of an address is not a domain */

	const bool address = memchr(host, ':', host_len) || strspn(host, "0123456789.") >= host_len;

	while (*(list += strspn(list, ", "))) {
		const char *name = list;
		size_t len = strcspn(name, ", ");

		list += len;

		if (len == 1 && *name == '*') {
			return true;
		}

		if (*name == '.' || *name == '[') {
			name++;
			len--;
		}

		if (len && name[len - 1] == ']') {
			len--;
		}

		if (!len || len > host_len || strncasecmp(host + host_len - len, name, len)) {
			continue;
		}

		if (len == host_len || (!address && host[host_len - len - 1] == '.')) {
			return true;
		}
	}

	return false;
}

#endif /* OCRE_PLATFORM_COMMON_NO_PROXY_H */
