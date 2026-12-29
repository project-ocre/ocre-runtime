/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_COMMON_PROXY_H
#define OCRE_PLATFORM_COMMON_PROXY_H

/**
 * @file
 * @brief The proxy for the downloads of Zephyr and NuttX, from the same environment variables as on Linux
 *
 * libcurl does this on Linux. The functions are static, as the ones of download.h, which has to be included first.
 */

#include <poll.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>

/** For the name of the variable. Its value can have a password. */
#define ERROR_PROXY	    "The proxy in '%s' is not valid. A valid one is, for example, http://example.com:3128"
/** The status 407 */
#define ERROR_PROXY_LOGIN   "The proxy needs another user or password"
/** For the name of the server */
#define ERROR_PROXY_REFUSED "The proxy does not connect to '%.64s'"

/** The HTTP status if the proxy does not accept the user and the password */
#define PROXY_STATUS_LOGIN  407

/** The proxy for one URL. If there is none, everything is NULL. */
struct proxy {
	char *url;     /**< Without the user and the password */
	char *host;    /**< Without the brackets of an IPv6 address */
	char *port;    /**< Always there */
	char *headers; /**< The line for the user and the password, with its end. It is empty without them. */
};

/** Free what find_proxy() has allocated. Nothing is there after this. */
static void free_proxy(struct proxy *proxy)
{
	/* The others are in the same memory */

	free(proxy->url);
	*proxy = (struct proxy){0};
}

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

/** The value of a hexadecimal digit, or -1 if it is something else */
static int hex_digit(char c)
{
	static const char digits[] = "0123456789abcdef";
	const char *digit = c ? strchr(digits, c | 0x20) : NULL;

	/* The others with this bit are not letters */

	return digit && (c >= 'A' || c <= '9') ? digit - digits : -1;
}

/** Write a user and a password in the way of HTTP: "%40" is a '@', and the result is in base64. Returns the end. */
static char *put_login(char *out, const char *login, size_t len)
{
	static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	unsigned int bits = 0;
	int count = 0;

	for (size_t i = 0; i < len; i++) {
		unsigned char c = login[i];

		if (c == '%' && i + 2 < len && hex_digit(login[i + 1]) >= 0 && hex_digit(login[i + 2]) >= 0) {
			c = hex_digit(login[i + 1]) << 4 | hex_digit(login[i + 2]);
			i += 2;
		}

		bits = bits << 8 | c;
		count += 8;

		while (count >= 6) {
			count -= 6;
			*out++ = digits[bits >> count & 0x3f];
		}
	}

	if (count) {
		*out++ = digits[bits << (6 - count) & 0x3f];
		*out++ = '=';

		if (count == 2) {
			*out++ = '=';
		}
	}

	return out;
}

/**
 * @brief Find the proxy for a URL
 *
 * @param proxy The result. Free it with free_proxy() in any case.
 * @param url The URL, with http or https. If it has no server, there is no proxy.
 *
 * @return 0 on success, also if there is no proxy. If what is in the variable is not valid, this calls fail() and
 * returns -1.
 */
static int find_proxy(struct proxy *proxy, const char *url)
{
	static const char authorization[] = "Proxy-Authorization: Basic ";
	static const char http[] = "http://";
	const char *host;

	*proxy = (struct proxy){0};

	const char *name = strncasecmp(url, "https:", strlen("https:")) ? "http_proxy" : "https_proxy";
	const char *value = getenv(name);
	const char *exceptions = getenv("no_proxy");
	const size_t host_len = find_host(url, &host);

	/* Without a server, the URL is not valid, so nobody has to get it */

	if (!host_len || !value || !*value || (exceptions && is_excluded(exceptions, host, host_len))) {
		return 0;
	}

	/* curl also accepts it without this */

	if (!strncasecmp(value, http, strlen(http))) {
		value += strlen(http);
	}

	size_t len = strlen(value);

	if (len && value[len - 1] == '/') {
		len--;
	}

	const char *login = value;
	size_t login_len = 0;

	for (const char *at; (at = memchr(value, '@', len));) {
		len -= at + 1 - value;
		value = at + 1;
		login_len = at - login;
	}

	/* The URL, the name and the port again, and four characters for three of the login */

	char *out = malloc(strlen(http) + 2 * (len + 1) + sizeof(authorization) + 4 * (login_len / 3 + 1) + 2);
	if (!out) {
		fail(ERROR_NO_MEMORY);
		return -1;
	}

	proxy->url = out;
	strcpy(out, http);
	out += strlen(http);
	memcpy(out, value, len);
	out += len;
	*out++ = '\0';

	proxy->host = out;
	memcpy(out, value, len);
	out += len;
	*out++ = '\0';

	proxy->headers = out;

	if (login_len) {
		strcpy(out, authorization);
		out = put_login(out + strlen(authorization), login, login_len);
		strcpy(out, "\r\n");
	} else {
		*out = '\0';
	}

	const bool brackets = proxy->host[0] == '[';
	char *end = brackets ? strchr(proxy->host, ']') : proxy->host + strcspn(proxy->host, ":");

	proxy->host += brackets ? 1 : 0;
	proxy->port = end ? strchr(end, ':') : NULL;

	const size_t digits = proxy->port ? strspn(proxy->port + 1, "0123456789") : 0;

	if (!digits || digits > 5 || proxy->port[1 + digits] || end == proxy->host ||
	    proxy->port != end + (brackets ? 1 : 0) || strpbrk(proxy->host, "/?# \r\n")) {
		fail(ERROR_PROXY, name);
		free_proxy(proxy);
		return -1;
	}

	*end = '\0';
	proxy->port++;

	return 0;
}

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
/** Read the answer of the proxy to its end, but nothing after it. Returns the status, or 0 on error. */
static int read_proxy_answer(int sock)
{
	char c = '\0';
	char start[sizeof("HTTP/1.1 200")] = {0};
	struct pollfd pfd = {.fd = sock, .events = POLLIN};
	bool empty = false;

	/* More than this is not an answer for us */

	for (size_t len = 0; len < 8192; len++) {
		const char last = c;
		const int ready = poll(&pfd, 1, OCRE_PLATFORM_DOWNLOAD_TIMEOUT_SECONDS * 1000);

		if (ready <= 0 || recv(sock, &c, 1, 0) != 1) {
			fail(ready ? ERROR_ANSWER : ERROR_TOO_SLOW);
			return 0;
		}

		if (len < sizeof(start) - 1) {
			start[len] = c;
		}

		if (c == '\n' && empty) {
			/* The end is a line without anything */

			return !strncmp(start, "HTTP/1.", strlen("HTTP/1.")) ? atoi(start + strlen("HTTP/1.1 ")) : 0;
		}

		empty = c == '\n' || (c == '\r' && last == '\n');
	}

	return 0;
}

/**
 * @brief Ask the proxy to connect to the server
 *
 * After this, the connection is as if it was one to the server.
 *
 * @param sock The connection to the proxy
 * @param proxy The proxy
 * @param host The name of the server. An IPv6 address needs brackets.
 * @param port Its port
 *
 * @return 0 on success. Otherwise this calls fail(), and returns -1.
 */
static int ask_proxy(int sock, const struct proxy *proxy, const char *host, const char *port)
{
	static const char format[] = "CONNECT %s:%s HTTP/1.1\r\nHost: %s:%s\r\n%s\r\n";
	const size_t size = sizeof(format) + 2 * (strlen(host) + strlen(port)) + strlen(proxy->headers);

	char *request = malloc(size);
	if (!request) {
		fail(ERROR_NO_MEMORY);
		return -1;
	}

	const size_t len = snprintf(request, size, format, host, port, host, port, proxy->headers);
	size_t sent = 0;
	ssize_t n = 1;

	while (sent < len && n > 0) {
		n = send(sock, request + sent, len - sent, 0);
		sent += n > 0 ? n : 0;
	}

	free(request);

	const int status = n > 0 ? read_proxy_answer(sock) : 0;

	if (status / 100 == 2) {
		return 0;
	}

	if (status == PROXY_STATUS_LOGIN) {
		fail(ERROR_PROXY_LOGIN);
	} else if (status) {
		fail(ERROR_PROXY_REFUSED, host);
	} else {
		fail(ERROR_ANSWER);
	}

	return -1;
}
#endif

#endif /* OCRE_PLATFORM_COMMON_PROXY_H */
