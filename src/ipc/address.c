/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <netdb.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

#include <ocre/ipc/address.h>

static bool is_port(const char *text)
{
	const size_t len = strlen(text);

	/* Zero is any port that is free */

	return len > 0 && len <= 5 && strspn(text, "0123456789") == len && atoi(text) <= 65535;
}

static int parse_tcp(const char *text, struct ocre_ipc_address *address, struct ocre_error *error)
{
	const bool brackets = text[0] == '[';
	const char *host = brackets ? text + 1 : text;
	const size_t len = strcspn(host, brackets ? "]" : ":");
	const char *port = host + len;

	if (brackets && *port == ']') {
		port++;
	} else if (brackets) {
		port = "?";
	}

	if (len == 0 || len >= sizeof(address->host) || memchr(host, '/', len)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Invalid host in 'tcp://%s'. Use tcp://HOST:PORT", text);
		return -1;
	}

	if (!brackets && strchr(port, ':') != strrchr(port, ':')) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "Invalid address 'tcp://%s'. Use tcp://[ADDRESS]:PORT for IPv6", text);
		return -1;
	}

	if (*port != '\0' && (*port != ':' || !is_port(port + 1))) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Invalid port in 'tcp://%s'. Use tcp://HOST:PORT", text);
		return -1;
	}

	memcpy(address->host, host, len);
	strcpy(address->port, *port ? port + 1 : OCRE_IPC_DEFAULT_PORT);

	return 0;
}

int ocre_ipc_address_parse(const char *text, struct ocre_ipc_address *address, struct ocre_error *error)
{
	*address = (struct ocre_ipc_address){0};

	if (!strncmp(text, "tcp://", 6)) {
		return parse_tcp(text + 6, address, error);
	}

	address->path = strncmp(text, "unix://", 7) ? text : text + 7;

	if (strstr(address->path, "://")) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "Unknown kind of address '%s'. Use unix://PATH or tcp://HOST:PORT", text);
		return -1;
	}

	if (address->path[0] == '\0') {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no path in the address '%s'", text);
		return -1;
	}

	return 0;
}

bool ocre_ipc_address_is_loopback(const struct ocre_ipc_address *address)
{
	return !address->path && (!strcmp(address->host, "127.0.0.1") || !strcmp(address->host, "::1"));
}

struct addrinfo *ocre_ipc_address_resolve(const struct ocre_ipc_address *address, int flags, struct ocre_error *error)
{
	struct addrinfo *list = NULL;
	const struct addrinfo hints = {.ai_socktype = SOCK_STREAM, .ai_flags = flags | AI_NUMERICSERV};

	const int rc = getaddrinfo(address->host, address->port, &hints, &list);

	if (rc) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to find '%s': %s", address->host,
			       rc == EAI_SYSTEM ? strerror(errno) : gai_strerror(rc));
		return NULL;
	}

	return list;
}
