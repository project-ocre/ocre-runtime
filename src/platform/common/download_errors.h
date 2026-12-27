/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_COMMON_DOWNLOAD_ERRORS_H
#define OCRE_PLATFORM_COMMON_DOWNLOAD_ERRORS_H

/* Why a download has failed. The user sees "Failed to download 'URL': " and one of these, and they are the same on all
 * the systems. What only one system can find out has its text there.
 */

#include <string.h>

/* With the end of the string. The name of the server can be longer, but not in a message. */
#define SERVER_SIZE	     65

#define ERROR_INVALID_URL    "The URL is not valid. A valid one is, for example, http://example.com/image.wasm"
#define ERROR_SCHEMA	     "Only http and https are supported"
#define ERROR_NO_HTTPS	     "Only http is supported. This firmware has no https"
#define ERROR_ADDRESS	     "Failed to find the address of '%.64s'"
#define ERROR_CONNECT	     "Failed to connect to '%.64s': %s"
#define ERROR_TOO_SLOW	     "The server is too slow, or does not answer"
#define ERROR_ANSWER	     "The answer of the server is not complete, or not valid"
#define ERROR_STATUS	     "The server answered with the status %d"
#define ERROR_UNKNOWN_LENGTH "The server does not tell the length, so the file could be incomplete"
#define ERROR_REDIRECTIONS   "Too many redirections. The maximum is %d"
#define ERROR_NOT_ENCRYPTED  "The server redirects from https to http, which is not allowed"
#define ERROR_TLS	     "The TLS handshake with '%.64s' failed. The server may need another version of TLS"
#define ERROR_NOT_TRUSTED    "The certificate of '%.64s' is not trusted"
#define ERROR_EXPIRED	     "The certificate of '%.64s' has expired, or is not valid yet"
#define ERROR_WRONG_NAME     "The certificate of the server is not for '%.64s'"
#define ERROR_CREATE_FILE    "Failed to create file '%s': %s"
#define ERROR_WRITE_FILE     "Failed to write the file: %s"
#define ERROR_NO_MEMORY	     "Not enough memory"

/* Get the name of the server from a URL. If there is none, as in some redirections, the server stays the same. */
static inline void get_server(char server[SERVER_SIZE], const char *url)
{
	const char *start = strstr(url, "://");

	/* It can also be a part of a path */

	if (!start || url + strcspn(url, "/?#") != start + 1) {
		return;
	}

	start += strlen("://");

	size_t len = strcspn(start, "/?#");

	/* There can be a user and a password before it */

	for (const char *at; (at = memchr(start, '@', len));) {
		len -= at + 1 - start;
		start = at + 1;
	}

	/* And a port after it. An IPv6 address is in brackets, and also has colons. */

	const size_t end = *start == '[' ? strcspn(start, "]") + 1 : strcspn(start, ":");

	len = end < len ? end : len;
	len = len < SERVER_SIZE ? len : SERVER_SIZE - 1;
	memcpy(server, start, len);
	server[len] = '\0';
}

#endif /* OCRE_PLATFORM_COMMON_DOWNLOAD_ERRORS_H */
