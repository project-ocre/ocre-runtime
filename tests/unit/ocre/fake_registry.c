/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fake_registry.h"
#include "http_server.h"

#define TOKEN "good-token"

static int port;

/* The answer that is being made. There is only one thread. */
static char *answer;
static size_t answer_size;

static void add_log(struct fake_registry *registry, const char *format, ...)
{
	va_list args;
	const size_t len = strlen(registry->log);

	va_start(args, format);
	vsnprintf(registry->log + len, sizeof(registry->log) - len, format, args);
	va_end(args);
}

static void respond(const char *status, const char *header, const char *data, size_t size, size_t length)
{
	char head[2048];
	const int len =
		snprintf(head, sizeof(head), "HTTP/1.1 %s\r\n%sContent-Length: %zu\r\nConnection: close\r\n\r\n",
			 status, header, length);

	answer = malloc(len + size + 1);
	memcpy(answer, head, len);
	memcpy(answer + len, data, size);
	answer_size = len + size;
}

/* Find a file in the tar file */
static const char *find(const struct fake_registry *registry, const char *name, size_t *size)
{
	for (size_t i = 0; i + 512 <= registry->size && registry->data[i];) {
		const char *header = registry->data + i;

		*size = strtoul(header + 124, NULL, 8);

		if (!strcmp(header, name)) {
			return header + 512;
		}

		i += 512 + (*size + 511) / 512 * 512;
	}

	return NULL;
}

/* Copy a header, or an empty text */
static void get_header(const char *request, const char *name, char *value, size_t size)
{
	char start[64];

	snprintf(start, sizeof(start), "\r\n%s: ", name);

	const char *header = strcasestr(request, start);

	snprintf(value, size, "%.*s", header ? (int)strcspn(header + strlen(start), "\r") : 0,
		 header ? header + strlen(start) : "");
}

static bool is_allowed(const struct fake_registry *registry, const char *authorization)
{
	char basic[256];

	snprintf(basic, sizeof(basic), "Basic %s", registry->login ? registry->login : "-");

	switch (registry->access) {
		case FAKE_PUBLIC:
			return true;
		case FAKE_BASIC:
			return !strcmp(authorization, basic);
		default:
			return !strcmp(authorization, "Bearer " TOKEN);
	}
}

static void refuse(const struct fake_registry *registry)
{
	char header[512];

	if (registry->challenge) {
		snprintf(header, sizeof(header), "%s\r\n", registry->challenge);
	} else if (registry->access == FAKE_BASIC) {
		snprintf(header, sizeof(header), "WWW-Authenticate: Basic realm=\"all\"\r\n");
	} else {
		snprintf(header, sizeof(header),
			 "WWW-Authenticate: Basic realm=\"all\"\r\n"
			 "www-authenticate: Bearer realm=\"http://127.0.0.1:%d/token\",service=\"the registry\"\r\n",
			 port);
	}

	respond("401 Unauthorized", header, "{}", 2, 2);
}

static void give_token(const struct fake_registry *registry, const char *authorization)
{
	char basic[256];
	const char *text = registry->token ? registry->token : "{\"token\":\"" TOKEN "\",\"expires_in\":60}";

	snprintf(basic, sizeof(basic), "Basic %s", registry->login ? registry->login : "-");

	/* Whoever gives no login only gets a token for what is public */

	if (*authorization && strcmp(authorization, basic)) {
		respond("401 Unauthorized", "", "", 0, 0);
	} else if (registry->access == FAKE_LOGIN && !*authorization) {
		respond("403 Forbidden", "", "", 0, 0);
	} else {
		respond("200 OK", "", text, strlen(text), strlen(text));
	}
}

static bool is_part(const char *hex, const char *digits)
{
	return digits && !strncmp(hex, digits, strlen(digits));
}

static void send_part(struct fake_registry *registry, const char *hex, bool is_blob, const char *range)
{
	char name[128];
	size_t size;
	size_t start = 0;

	snprintf(name, sizeof(name), "blobs/sha256/%.64s", hex);

	const char *data = find(registry, name, &size);

	if (!data || is_part(hex, registry->missing)) {
		respond("404 Not Found", "", "{}", 2, 2);
		return;
	}

	if (!registry->ignores_range) {
		sscanf(range, "bytes=%zu-", &start);
	}

	const bool cut = is_part(hex, registry->cut) && registry->cuts && size - start > registry->cut_size;

	registry->cuts -= cut ? 1 : 0;
	respond(start ? "206 Partial Content" : "200 OK", !is_blob && registry->header ? registry->header : "",
		data + start, cut ? registry->cut_size : size - start, size - start);

	if (is_part(hex, registry->damaged)) {
		answer[answer_size - 1] ^= 1;
	}
}

/* The digest of the only image in index.json */
static const char *get_root(const struct fake_registry *registry)
{
	size_t size;
	const char *index = find(registry, "index.json", &size);
	const char *digest = memmem(index, size, "\"sha256:", strlen("\"sha256:"));

	return digest + strlen("\"sha256:");
}

/* Only 4 digits of a digest */
static void log_request(struct fake_registry *registry, const char *path, const char *host, const char *authorization,
			const char *range)
{
	const char *digest = strstr(path, "sha256");
	const char *end = path + strcspn(path, " ");

	if (!strncmp(host, "localhost", strlen("localhost"))) {
		add_log(registry, "localhost");
	}

	if (digest && digest < end) {
		/* A list of signatures has the digest as its tag */

		add_log(registry, "%.*s%s%.4s", (int)(digest - path), path,
			digest[strlen("sha256")] == '-' ? "tag-" : "", digest + strlen("sha256:"));
	} else {
		add_log(registry, "%.*s", (int)(end - path), path);
	}

	add_log(registry, *authorization ? " (%s)" : "", authorization);
	add_log(registry, *range ? " %s" : "", range);
	add_log(registry, "\n");
}

static char *handle(void *arg, const char *request, size_t *size)
{
	char authorization[256];
	char range[64];
	char host[128];
	struct fake_registry *registry = arg;
	const char *path = strchr(request, ' ') + 1;

	/* If we are the proxy, this is a complete URL */

	get_header(request, "Authorization", authorization, sizeof(authorization));
	get_header(request, "Range", range, sizeof(range));
	get_header(request, "Host", host, sizeof(host));
	log_request(registry, path, host, authorization, range);

	const char *manifest = strstr(path, "/manifests/");
	const char *blob = strstr(path, "/blobs/sha256:");

	answer = NULL;

	if (!strncmp(path, "/token", strlen("/token"))) {
		give_token(registry, authorization);
	} else if (!strncmp(path, "/cdn/", strlen("/cdn/"))) {
		/* As the storage of the large providers: it has its own way to know who is allowed */

		if (*authorization) {
			respond("400 Bad Request", "", "", 0, 0);
		} else {
			send_part(registry, blob + strlen("/blobs/sha256:"), true, range);
		}
	} else if (!is_allowed(registry, authorization)) {
		refuse(registry);
	} else if (registry->without_path && strstr(path, registry->without_path)) {
		respond("404 Not Found", "", "{}", 2, 2);
	} else if (strstr(path, "/referrers/") || strstr(path, "/manifests/sha256-")) {
		/* index.json has the signatures. The image is there too, but nobody has to care. */

		size_t length;
		const char *index = find(registry, "index.json", &length);

		if (!strstr(path, "/referrers/") == registry->has_no_referrers && memmem(index, length, "bundle", 6)) {
			respond("200 OK", "", index, length, length);
		} else if (strstr(path, "/referrers/") && !registry->has_no_referrers) {
			respond("200 OK", "", "{\"manifests\":[]}", 16, 16);
		} else {
			respond("404 Not Found", "", "{}", 2, 2);
		}
	} else if (manifest && registry->status) {
		respond(registry->status, registry->header ? registry->header : "", "{}", 2, 2);
	} else if (manifest) {
		const char *name = manifest + strlen("/manifests/");

		send_part(registry, strncmp(name, "sha256:", 7) ? get_root(registry) : name + 7, false, "");
	} else if (blob && registry->redirection) {
		char header[512];

		snprintf(header, sizeof(header), "Location: %s%.*s\r\n", registry->redirection, (int)strcspn(blob, " "),
			 blob);
		respond("307 Temporary Redirect", header, "", 0, 0);
	} else if (blob) {
		send_part(registry, blob + strlen("/blobs/sha256:"), true, range);
	} else {
		respond("200 OK", "", "{}", 2, 2);
	}

	*size = answer_size;

	return answer;
}

int fake_registry_start(struct fake_registry *registry)
{
	port = http_server_start("", 0);
	http_server_set_handler(handle, registry);
	setenv("no_proxy", "127.0.0.1,localhost", 1);

	return port;
}

void fake_registry_stop(void)
{
	http_server_stop();
}
