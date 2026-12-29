/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_COMMON_DOWNLOAD_ERRORS_H
#define OCRE_PLATFORM_COMMON_DOWNLOAD_ERRORS_H

/**
 * @file
 * @brief Why a download has failed
 *
 * The user sees "Failed to download 'URL': " and one of these, and they are the same on all the systems. What only one
 * system can find out has its text there.
 */

#include <string.h>

/** With the end of the string. The name of the server can be longer, but not in a message. */
#define SERVER_SIZE	     65

/** The URL cannot be understood */
#define ERROR_INVALID_URL    "The URL is not valid. A valid one is, for example, http://example.com/image.wasm"
/** The URL has something else than http and https */
#define ERROR_SCHEMA	     "Only http and https are supported"
/** The same as ERROR_SCHEMA, without CONFIG_OCRE_DOWNLOAD_HTTPS */
#define ERROR_NO_HTTPS	     "Only http is supported. This firmware has no https"
/** For the name of the server */
#define ERROR_ADDRESS	     "Failed to find the address of '%.64s'"
/** For the name of the server, and the error of the system */
#define ERROR_CONNECT	     "Failed to connect to '%.64s': %s"
/** Check OCRE_PLATFORM_DOWNLOAD_TIMEOUT_SECONDS */
#define ERROR_TOO_SLOW	     "The server is too slow, or does not answer"
/** For example, the connection has ended too early */
#define ERROR_ANSWER	     "The answer of the server is not complete, or not valid"
/** For the HTTP status */
#define ERROR_STATUS	     "The server answered with the status %d"
/** There is no length in the answer, and also no other way to know its end */
#define ERROR_UNKNOWN_LENGTH "The server does not tell the length, so the file could be incomplete"
/** For OCRE_PLATFORM_DOWNLOAD_MAX_REDIRECTIONS */
#define ERROR_REDIRECTIONS   "Too many redirections. The maximum is %d"
/** After a redirection. The user asked for https. */
#define ERROR_NOT_ENCRYPTED  "The server redirects from https to http, which is not allowed"
/** For the name of the server */
#define ERROR_TLS	     "The TLS handshake with '%.64s' failed. The server may need another version of TLS"
/** For the name of the server */
#define ERROR_NOT_TRUSTED    "The certificate of '%.64s' is not trusted"
/** For the name of the server */
#define ERROR_EXPIRED	     "The certificate of '%.64s' has expired, or is not valid yet"
/** For the name of the server */
#define ERROR_WRONG_NAME     "The certificate of the server is not for '%.64s'"
/** The proxy has answered with PROXY_STATUS_LOGIN */
#define ERROR_PROXY_LOGIN    "The proxy needs another user or password"
/** For the name of the server, if the proxy answers with any other error */
#define ERROR_PROXY_REFUSED  "The proxy does not connect to '%.64s'"
/** For the path of the file, and the error of the system */
#define ERROR_CREATE_FILE    "Failed to create file '%s': %s"
/** For the error of the system */
#define ERROR_WRITE_FILE     "Failed to write the file: %s"
/** There is no memory for the download itself */
#define ERROR_NO_MEMORY	     "Not enough memory"

/** The HTTP status if the proxy does not accept the user and the password */
#define PROXY_STATUS_LOGIN   407

/**
 * @brief Get the name of the server from a URL
 *
 * @param[in,out] server The name, which is cut if it is too long. If there is none in the URL, as in some redirections,
 * it stays the same.
 * @param url The URL
 */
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
