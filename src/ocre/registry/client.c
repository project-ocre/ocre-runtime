/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include <ocre/error.h>
#include <ocre/platform/download.h>
#include <ocre/platform/sha256.h>

#include "../oci/digest.h"
#include "../oci/json.h"
#include "../oci/signature.h"
#include "../oci/text.h"
#include "../util/directory.h"
#include "client.h"
#include "login.h"
#include "settings.h"

/* How many times a part is continued after the connection was lost, and how long to wait before */
#define MAX_RETRIES	    5
#define RETRY_DELAY_SECONDS 1

/* For the answer with a token */
#define MAX_TOKEN_SIZE	    (64 * 1024)

#define HEX_SIZE	    (2 * OCRE_OCI_DIGEST_SIZE)

/* The names of Docker Hub in an image and in the network are not the same */
#define DOCKER_HUB	    "docker.io"
#define DOCKER_HUB_SERVER   "registry-1.docker.io"

static const char accept_documents[] = "Accept: application/vnd.oci.image.index.v1+json, "
				       "application/vnd.oci.image.manifest.v1+json, "
				       "application/vnd.docker.distribution.manifest.list.v2+json, "
				       "application/vnd.docker.distribution.manifest.v2+json";

/* The registry itself, or its mirror */
struct server {
	char *host; /* As in the name of an image */
	char *path; /* The name of the image there */
	char *url;  /* With the version of the interface, and a '/' at its end */
	char *login;
	char *authorization; /* The header for the next requests, or NULL */
	struct ocre_registry_settings settings;
};

struct ocre_registry {
	const struct ocre_oci_reference *reference;
	const struct ocre_registry_options *options;
	struct ocre_platform_downloads *downloads;
	struct server servers[2]; /* The mirror comes first */
	size_t count;
};

/* Where the data goes: a file, a text, or nowhere */
struct sink {
	int fd; /* Or negative */
	char *text;
	size_t max_size;
	size_t size; /* What has arrived */
	struct ocre_platform_sha256 *hash;
	bool failed; /* Because of us, so there is no reason to try it again */
};

/* One request, with the headers of its answer that are important */
struct exchange {
	const struct ocre_registry *registry;
	struct sink *sink;
	struct ocre_error *error;
	int status;
	size_t skip; /* What is already there, but the server sends it again */
	char *challenge;
	char *location;
	unsigned long retry_after;
};

static int no_memory(struct ocre_error *error)
{
	ocre_error_set(error, OCRE_ERROR_FAILED, "There is not enough memory");

	return -1;
}

static void replace_text(char **text, char *new_text)
{
	free(*text);
	*text = new_text;
}

static void to_hex(const uint8_t *digest, char hex[HEX_SIZE + 1])
{
	for (int i = 0; i < OCRE_OCI_DIGEST_SIZE; i++) {
		sprintf(hex + 2 * i, "%02x", digest[i]);
	}
}

/* The answer */

/* The specification asks to show it: Warning: 299 - "The text". It comes from the server, so it must not do anything in
 * the terminal.
 */
static void show_warning(const struct ocre_registry *registry, const char *value)
{
	const char *start = strchr(value, '"');
	const char *end = strrchr(value, '"');

	if (!registry->options->warning || strncmp(value, "299 ", strlen("299 ")) || !start || end == start) {
		return;
	}

	char *text = malloc((size_t)(end - start));
	char *out = text;

	if (!text) {
		return;
	}

	for (const char *in = start + 1; in < end; in++) {
		in += *in == '\\' && in + 1 < end ? 1 : 0;
		*out++ = *in;
	}

	*out = '\0';

	if (ocre_oci_is_text(text, (size_t)(out - text))) {
		registry->options->warning(registry->options->arg, text);
	}

	free(text);
}

static void read_header(void *arg, const char *name, const char *value)
{
	struct exchange *exchange = arg;

	if (!strcasecmp(name, "WWW-Authenticate")) {
		/* If there are several, a token is the best one */

		if (!exchange->challenge || !strncasecmp(value, "Bearer ", strlen("Bearer "))) {
			replace_text(&exchange->challenge, strdup(value));
		}
	} else if (!strcasecmp(name, "Location")) {
		replace_text(&exchange->location, strdup(value));
	} else if (!strcasecmp(name, "Retry-After")) {
		/* It can also be a date. Then this is 0. */

		exchange->retry_after = strtoul(value, NULL, 10);
	} else if (!strcasecmp(name, "Warning")) {
		show_warning(exchange->registry, value);
	}
}

static int write_file(int fd, const char *data, size_t size)
{
	while (size) {
		const ssize_t written = write(fd, data, size);

		if (written <= 0) {
			errno = written ? errno : ENOSPC;
			return -1;
		}

		data += written;
		size -= (size_t)written;
	}

	return 0;
}

static int write_data(void *arg, const void *data, size_t size)
{
	struct exchange *exchange = arg;
	struct sink *sink = exchange->sink;
	const char *bytes = data;

	/* A server that does not know parts of files sends all of it */

	if (exchange->status == 200 && exchange->skip) {
		const size_t skipped = size < exchange->skip ? size : exchange->skip;

		exchange->skip -= skipped;
		bytes += skipped;
		size -= skipped;
	}

	if (size > sink->max_size - sink->size) {
		sink->failed = true;
		ocre_error_set(exchange->error, OCRE_ERROR_FAILED, "The registry sends more data than it should");
		return -1;
	}

	if (sink->text) {
		memcpy(sink->text + sink->size, bytes, size);
	} else if (sink->fd >= 0 && write_file(sink->fd, bytes, size)) {
		sink->failed = true;
		ocre_error_set(exchange->error, OCRE_ERROR_FAILED, "The image cannot be stored: %s", strerror(errno));
		return -1;
	}

	sink->size += size;

	if (sink->hash && ocre_platform_sha256_update(sink->hash, bytes, size)) {
		sink->failed = true;
		return no_memory(exchange->error);
	}

	return 0;
}

static void clear_exchange(struct exchange *exchange)
{
	replace_text(&exchange->challenge, NULL);
	replace_text(&exchange->location, NULL);
}

/* The request */

/* What a request needs besides its server */
struct demand {
	const char *accept; /* A header, or NULL */
	size_t offset;
	int messages;
	bool is_part; /* The registry has told that it is there */
};

static int send_request(struct exchange *exchange, const char *url, const char *authorization, const char *certificates,
			bool follow, const struct demand *demand, struct ocre_error *error)
{
	char range[48];
	const char *headers[4] = {0};
	size_t count = 0;

	if (demand->accept) {
		headers[count++] = demand->accept;
	}

	if (authorization) {
		headers[count++] = authorization;
	}

	if (demand->offset) {
		snprintf(range, sizeof(range), "Range: bytes=%zu-", demand->offset);
		headers[count++] = range;
	}

	const struct ocre_platform_request request = {
		.url = url,
		.headers = headers,
		.certificates = certificates,
		.keep_redirection = !follow,
		.status = &exchange->status,
		.write = write_data,
		.header = read_header,
		.arg = exchange,
		.messages = demand->messages,
	};

	clear_exchange(exchange);
	exchange->error = error;
	exchange->skip = demand->offset;

	return ocre_platform_download(exchange->registry->downloads, &request, error);
}

/* Where the name of the server ends in a URL */
static size_t get_origin_size(const char *url)
{
	const char *start = strstr(url, "://");

	start = start ? start + strlen("://") : url;

	return (size_t)(start - url) + strcspn(start, "/?#");
}

static bool is_same_server(const char *url, const char *other)
{
	const size_t size = get_origin_size(url);

	return size == get_origin_size(other) && !strncasecmp(url, other, size);
}

static bool is_https(const char *url)
{
	return !strncasecmp(url, "https:", strlen("https:"));
}

/* Send a request, and follow the redirections. Another server does not get the password, and has its own certificates.
 */
static int request_from(struct exchange *exchange, const struct server *server, const char *url,
			const struct demand *demand, struct ocre_error *error)
{
	char *current = strdup(url);
	int ret = current ? 0 : no_memory(error);

	for (int i = 0; !ret; i++) {
		const bool same = is_same_server(current, server->url);

		ret = send_request(exchange, current, same ? server->authorization : NULL,
				   same ? server->settings.certificates : NULL, !same, demand, error);

		if (ret || !exchange->location) {
			break;
		}

		if (is_https(current) && !is_https(exchange->location)) {
			ocre_error_set(error, OCRE_ERROR_FAILED,
				       "The server redirects from https to http, which is not allowed");
			ret = -1;
		} else if (i == OCRE_PLATFORM_DOWNLOAD_MAX_REDIRECTIONS) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Too many redirections. The maximum is %d",
				       OCRE_PLATFORM_DOWNLOAD_MAX_REDIRECTIONS);
			ret = -1;
		} else {
			replace_text(&current, exchange->location);
			exchange->location = NULL;
		}
	}

	free(current);

	return ret;
}

/* Tokens */

/* Get a parameter of WWW-Authenticate: Bearer realm="https://ghcr.io/token",service="ghcr.io". Returns a text to be
 * freed, or NULL if it is not there.
 */
static char *get_parameter(const char *challenge, const char *name)
{
	const char *next = challenge + strcspn(challenge, " ");
	char *text = malloc(strlen(challenge) + 1);

	while (text && *(next += strspn(next, " ,\t"))) {
		const size_t len = strcspn(next, "= ,");
		const bool found = len == strlen(name) && !strncasecmp(next, name, len);
		char *out = text;

		next += len;
		next += strspn(next, "= ");

		if (*next == '"') {
			for (next++; *next && *next != '"'; next++) {
				next += *next == '\\' && next[1] ? 1 : 0;
				*out++ = *next;
			}

			next += *next ? 1 : 0;
		} else {
			while (*next && *next != ',' && *next != ' ') {
				*out++ = *next++;
			}
		}

		*out = '\0';

		if (found) {
			return text;
		}
	}

	free(text);

	return NULL;
}

/* Everything that has a meaning in a URL gets a '%' */
static char *encode_for_url(const char *text)
{
	static const char allowed[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~:/";
	char *encoded = malloc(3 * strlen(text) + 1);
	char *out = encoded;

	for (; encoded && *text; text++) {
		if (strchr(allowed, *text)) {
			*out++ = *text;
		} else {
			out += sprintf(out, "%%%02X", (unsigned char)*text);
		}
	}

	if (encoded) {
		*out = '\0';
	}

	return encoded;
}

/* The address for the token, or NULL if the challenge is not valid or there is not enough memory */
static char *make_token_url(const struct server *server, const char *challenge)
{
	char *realm = get_parameter(challenge, "realm");
	char *service = get_parameter(challenge, "service");
	char *scope = get_parameter(challenge, "scope");
	char *url = NULL;

	/* Without it, the token would only be for the registry itself */

	if (!scope && server->path) {
		scope = ocre_util_path("repository:%s:pull", server->path);
	}

	char *encoded_service = encode_for_url(service ? service : "");
	char *encoded_scope = encode_for_url(scope ? scope : "");

	if (realm && strstr(realm, "://") && encoded_service && encoded_scope) {
		url = ocre_util_path("%s%sservice=%s%s%s", realm, strchr(realm, '?') ? "&" : "?", encoded_service,
				     *encoded_scope ? "&scope=" : "", encoded_scope);
	}

	free(realm);
	free(service);
	free(scope);
	free(encoded_service);
	free(encoded_scope);

	return url;
}

/* Make the header from the answer with the token. NULL if there is none. */
static char *make_token_header(const char *text, size_t size)
{
	static const char *const names[] = {"token", "access_token"};
	static const char header[] = "Authorization: Bearer ";
	struct ocre_oci_json answer;
	struct ocre_oci_json token;

	if (ocre_oci_json_parse(text, size, &answer)) {
		return NULL;
	}

	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		if (ocre_oci_json_get(&answer, names[i], &token) <= 0 || token.type != OCRE_OCI_JSON_STRING) {
			continue;
		}

		char *line = malloc(strlen(header) + token.size + 1);

		if (!line) {
			return NULL;
		}

		strcpy(line, header);

		const char *value = line + strlen(header);

		/* It must not be able to add another line */

		if (!ocre_oci_json_copy(&token, line + strlen(header)) && *value && !strpbrk(value, " \r\n\t")) {
			return line;
		}

		free(line);
	}

	return NULL;
}

static void not_found(const struct ocre_oci_reference *reference, struct ocre_error *error)
{
	ocre_error_set(error, OCRE_ERROR_NOT_FOUND, "'%s/%s%s%s' does not exist, or it is private", reference->host,
		       reference->path, reference->digest ? "@" : ":",
		       reference->digest ? reference->digest : reference->tag);
}

/* Who is not allowed to see an image is not told if it exists */
static void refused(const struct ocre_registry *registry, const struct server *server, struct ocre_error *error)
{
	if (server->login || !registry->reference) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "'%s' does not accept this user and password", server->host);
	} else {
		not_found(registry->reference, error);
	}
}

/* Tell why there is no file in an answer */
static void explain_status(const struct exchange *exchange, const struct server *server, bool is_part,
			   struct ocre_error *error)
{
	const int status = exchange->status;

	if (status == 401 || status == 403) {
		refused(exchange->registry, server, error);
	} else if (status == 404 && is_part) {
		ocre_error_set(error, OCRE_ERROR_NOT_FOUND, "The registry has no image for this name anymore");
	} else if (status == 404 && exchange->registry->reference) {
		not_found(exchange->registry->reference, error);
	} else if (status == 429) {
		if (exchange->retry_after) {
			ocre_error_set(error, OCRE_ERROR_FAILED,
				       "The registry allows no more downloads now. Try again in %lu seconds",
				       exchange->retry_after);
		} else {
			ocre_error_set(error, OCRE_ERROR_FAILED,
				       "The registry allows no more downloads now. Try again later");
		}
	} else {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The server answered with the status %d", status);
	}
}

static int get_token(struct ocre_registry *registry, struct server *server, const char *challenge,
		     struct ocre_error *error)
{
	int ret = -1;
	const struct demand demand = {.messages = -1};
	struct sink sink = {.text = malloc(MAX_TOKEN_SIZE), .max_size = MAX_TOKEN_SIZE};
	struct exchange exchange = {.registry = registry, .sink = &sink};
	char *url = make_token_url(server, challenge);
	char *login = server->login ? ocre_util_path("Authorization: Basic %s", server->login) : NULL;

	if (!sink.text || (server->login && !login)) {
		no_memory(error);
	} else if (!url || (is_https(server->url) && !is_https(url))) {
		/* The password would be visible in the network */

		ocre_error_set(error, OCRE_ERROR_FAILED, "The registry does not tell where to get a token");
	} else {
		/* Many registries have another server for this. It still only gets the password, and nobody after it.
		 */

		ret = send_request(&exchange, url, login,
				   is_same_server(url, server->url) ? server->settings.certificates : NULL, false,
				   &demand, error);

		if (!ret && exchange.status != 200) {
			explain_status(&exchange, server, false, error);
			ret = -1;
		}

		if (!ret) {
			replace_text(&server->authorization, make_token_header(sink.text, sink.size));

			if (!server->authorization) {
				ocre_error_set(error, OCRE_ERROR_FAILED, "The registry has sent no token");
				ret = -1;
			}
		}
	}

	clear_exchange(&exchange);
	free(sink.text);
	free(url);
	free(login);

	return ret;
}

static int authorize(struct ocre_registry *registry, struct server *server, const char *challenge,
		     struct ocre_error *error)
{
	if (!strncasecmp(challenge, "Bearer ", strlen("Bearer "))) {
		return get_token(registry, server, challenge, error);
	}

	if (strncasecmp(challenge, "Basic", strlen("Basic")) || !server->login) {
		refused(registry, server, error);
		return -1;
	}

	replace_text(&server->authorization, ocre_util_path("Authorization: Basic %s", server->login));

	return server->authorization ? 0 : no_memory(error);
}

/* Get a file from a server. The first answer often only tells how to get a token, and a token can also be too old. */
static int get_file(struct ocre_registry *registry, struct server *server, const char *url, const struct demand *demand,
		    struct sink *sink, struct ocre_error *error)
{
	struct exchange exchange = {.registry = registry, .sink = sink};
	int ret = request_from(&exchange, server, url, demand, error);

	if (!ret && exchange.status == 401 && exchange.challenge) {
		ret = authorize(registry, server, exchange.challenge, error);
		ret = ret ? ret : request_from(&exchange, server, url, demand, error);
	}

	if (!ret && exchange.status != 200 && exchange.status != 206) {
		explain_status(&exchange, server, demand->is_part, error);

		/* The connection works, so it would be the same the next time */

		sink->failed = true;
		ret = -1;
	}

	clear_exchange(&exchange);

	return ret;
}

/* Open and close */

static bool starts_with(const char *text, const char *start)
{
	return !strncmp(text, start, strlen(start));
}

/* On the same computer, nobody can listen */
static bool is_local(const char *host)
{
	return starts_with(host, "127.") || !strcmp(host, "localhost") || starts_with(host, "localhost:");
}

/* The path is NULL if this is not about an image */
static int add_server(struct ocre_registry *registry, const char *host, const char *path, struct ocre_error *error)
{
	struct server *server = &registry->servers[registry->count++];
	const struct ocre_registry_options *options = registry->options;

	if (ocre_registry_settings_read(options->config_dir, host, &server->settings, error)) {
		return -1;
	}

	/* A certificate for this computer only makes sense with https */

	const bool http = options->plain_http || server->settings.plain_http ||
			  (is_local(host) && !server->settings.certificates);

	server->host = strdup(host);
	server->path = path ? strdup(path) : NULL;
	server->url =
		ocre_util_path("%s://%s/v2/%s%s", http ? "http" : "https",
			       strcmp(host, DOCKER_HUB) ? host : DOCKER_HUB_SERVER, path ? path : "", path ? "/" : "");
	server->login = ocre_registry_login_find(options->workdir, host);

	return server->host && server->url && (!path || server->path) ? 0 : no_memory(error);
}

/* A mirror can have all the images in a directory */
static int add_mirror(struct ocre_registry *registry, const char *mirror, const char *path, struct ocre_error *error)
{
	const size_t len = strcspn(mirror, "/");
	char *host = strndup(mirror, len);
	char *all = ocre_util_path("%s%s%s", mirror[len] ? mirror + len + 1 : "", mirror[len] ? "/" : "", path);

	const int ret = host && all ? add_server(registry, host, all, error) : no_memory(error);

	free(host);
	free(all);

	return ret;
}

static struct ocre_registry *create_registry(const struct ocre_registry_options *options, struct ocre_error *error)
{
	struct ocre_registry *registry = calloc(1, sizeof(*registry));

	if (!registry) {
		no_memory(error);
		return NULL;
	}

	registry->options = options;
	registry->downloads = ocre_platform_downloads_open(error);

	if (!registry->downloads) {
		free(registry);
		return NULL;
	}

	return registry;
}

struct ocre_registry *ocre_registry_open(const struct ocre_oci_reference *reference,
					 const struct ocre_registry_options *options, struct ocre_error *error)
{
	struct ocre_registry_settings settings = {0};
	struct ocre_registry *registry = create_registry(options, error);

	if (!registry) {
		return NULL;
	}

	registry->reference = reference;

	if (ocre_registry_settings_read(options->config_dir, reference->host, &settings, error) ||
	    (settings.mirror && add_mirror(registry, settings.mirror, reference->path, error)) ||
	    add_server(registry, reference->host, reference->path, error)) {
		ocre_registry_close(registry);
		registry = NULL;
	}

	ocre_registry_settings_clear(&settings);

	return registry;
}

void ocre_registry_close(struct ocre_registry *registry)
{
	if (!registry) {
		return;
	}

	for (size_t i = 0; i < registry->count; i++) {
		struct server *server = &registry->servers[i];

		free(server->host);
		free(server->path);
		free(server->url);
		free(server->login);
		free(server->authorization);
		ocre_registry_settings_clear(&server->settings);
	}

	struct ocre_platform_downloads *downloads = registry->downloads;

	free(registry);
	ocre_platform_downloads_close(downloads);
}

/* The parts of an image */

/* Only the last server tells why it failed. The mirror does not have to have everything, or to work at all. Returns
 * true if there is another one to ask.
 */
static bool try_next(const struct ocre_registry *registry, size_t index, int ret, struct ocre_error *problem,
		     struct ocre_error *error)
{
	const bool next = ret != OCRE_PLATFORM_DOWNLOAD_CANCELED && index + 1 < registry->count;

	if (!next) {
		ocre_error_set(error, problem->code, "%s",
			       problem->text ? problem->text : "There is not enough memory");
	}

	ocre_error_clear(problem);

	return next;
}

static int wrong_data(struct ocre_error *error)
{
	ocre_error_set(error, OCRE_ERROR_FAILED, "The data does not match its digest");

	return -1;
}

/* An index has other manifests, and a manifest has layers. Some registries send a wrong type, so look into it. */
static enum ocre_oci_media get_media(const char *text, size_t size)
{
	struct ocre_oci_json document;
	struct ocre_oci_json manifests;

	return !ocre_oci_json_parse(text, size, &document) && ocre_oci_json_get(&document, "manifests", &manifests) > 0
		       ? OCRE_OCI_MEDIA_INDEX
		       : OCRE_OCI_MEDIA_MANIFEST;
}

static int get_image_from(struct ocre_registry *registry, struct server *server, struct ocre_oci_descriptor *descriptor,
			  char **text, struct ocre_error *error)
{
	int ret = -1;
	const struct ocre_oci_reference *reference = registry->reference;
	const struct demand demand = {.accept = accept_documents, .messages = -1};
	char *url =
		ocre_util_path("%smanifests/%s", server->url, reference->digest ? reference->digest : reference->tag);
	struct sink sink = {
		.text = malloc(OCRE_OCI_MAX_DOCUMENT_SIZE + 1),
		.max_size = OCRE_OCI_MAX_DOCUMENT_SIZE,
		.hash = ocre_platform_sha256_create(),
	};

	if (!url || !sink.text || !sink.hash) {
		no_memory(error);
	} else {
		ret = get_file(registry, server, url, &demand, &sink, error);
	}

	if (!ret && ocre_platform_sha256_finish(sink.hash, descriptor->digest)) {
		ret = no_memory(error);
	}

	if (!ret && reference->digest) {
		uint8_t expected[OCRE_OCI_DIGEST_SIZE];

		ret = ocre_oci_digest_parse(reference->digest, expected) ||
				      memcmp(expected, descriptor->digest, sizeof(expected))
			      ? wrong_data(error)
			      : 0;
	}

	ocre_platform_sha256_destroy(sink.hash);
	free(url);

	if (ret) {
		free(sink.text);
		return ret;
	}

	sink.text[sink.size] = '\0';
	descriptor->size = sink.size;
	descriptor->media = get_media(sink.text, sink.size);
	*text = sink.text;

	return 0;
}

int ocre_registry_get_image(struct ocre_registry *registry, struct ocre_oci_descriptor *descriptor, char **text,
			    struct ocre_error *error)
{
	int ret = -1;

	for (size_t i = 0; i < registry->count; i++) {
		struct ocre_error problem = {0};

		ret = get_image_from(registry, &registry->servers[i], descriptor, text, &problem);

		if (!ret || !try_next(registry, i, ret, &problem, error)) {
			break;
		}
	}

	return ret;
}

/* Signatures */

/* Get a list of what belongs to an image. The specification calls them referrers. The text is NULL if there is no list.
 */
static int get_list(struct ocre_registry *registry, struct server *server, char *url, char **text, size_t *size,
		    struct ocre_error *error)
{
	int ret;
	const struct demand demand = {.accept = accept_documents, .messages = -1};
	struct sink sink = {.text = malloc(OCRE_OCI_MAX_DOCUMENT_SIZE + 1), .max_size = OCRE_OCI_MAX_DOCUMENT_SIZE};

	*text = NULL;
	ret = url && sink.text ? get_file(registry, server, url, &demand, &sink, error) : no_memory(error);
	free(url);

	if (ret) {
		free(sink.text);
		return ret;
	}

	sink.text[sink.size] = '\0';
	*text = sink.text;
	*size = sink.size;

	return 0;
}

static bool has_signature(const char *text, size_t size)
{
	struct ocre_oci_index index;
	bool found = false;

	if (!text || ocre_oci_index_parse(text, size, &index, NULL)) {
		return false;
	}

	for (size_t i = 0; i < index.count; i++) {
		found = found || index.entries[i].is_signature;
	}

	ocre_oci_index_free(&index);

	return found;
}

static int find_signatures_at(struct ocre_registry *registry, struct server *server, const char *hex, char **text,
			      size_t *size, struct ocre_error *error)
{
	struct ocre_error problem = {0};
	char *type = encode_for_url(OCRE_OCI_SIGNATURE_TYPE);
	int ret =
		get_list(registry, server,
			 type ? ocre_util_path("%sreferrers/sha256:%s?artifactType=%s", server->url, hex, type) : NULL,
			 text, size, &problem);

	free(type);
	ocre_error_clear(&problem);

	if (!ret || ret == OCRE_PLATFORM_DOWNLOAD_CANCELED) {
		return ret;
	}

	/* An old registry does not know this question. Then whoever signs an image writes the list, with this tag. */

	ret = get_list(registry, server, ocre_util_path("%smanifests/sha256-%s", server->url, hex), text, size,
		       &problem);

	if (ret && problem.code == OCRE_ERROR_NOT_FOUND) {
		ret = 0;
	} else if (ret) {
		ocre_error_set(error, problem.code, "%s", problem.text ? problem.text : "There is not enough memory");
	}

	ocre_error_clear(&problem);

	return ret;
}

int ocre_registry_find_signatures(struct ocre_registry *registry, const uint8_t digest[OCRE_OCI_DIGEST_SIZE],
				  bool needed, char **text, size_t *size, struct ocre_error *error)
{
	char hex[HEX_SIZE + 1];

	to_hex(digest, hex);

	for (size_t i = 0;; i++) {
		const bool is_last = i + 1 == registry->count;
		const int ret =
			find_signatures_at(registry, &registry->servers[i], hex, text, size, is_last ? error : NULL);

		/* A mirror can have the image without its signatures */

		if (is_last || ret == OCRE_PLATFORM_DOWNLOAD_CANCELED ||
		    (!ret && (!needed || has_signature(*text, *size)))) {
			return ret;
		}

		free(*text);
	}
}

/* Get the rest of a part. A layer can be large, so it goes on after the connection was lost. */
static int get_part_from(struct ocre_registry *registry, struct server *server, const char *url, const char *accept,
			 uint64_t size, struct sink *sink, int messages, struct ocre_error *error)
{
	int ret;

	for (int retry = 0;; retry++) {
		struct ocre_error problem = {0};
		const struct demand demand = {
			.accept = accept, .offset = sink->size, .messages = messages, .is_part = true};

		sink->failed = false;
		ret = get_file(registry, server, url, &demand, sink, &problem);

		if (!ret && sink->size < size) {
			ocre_error_set(&problem, OCRE_ERROR_FAILED,
				       "The answer of the server is not complete, or not valid");
			ret = -1;
		}

		/* If nothing has arrived at all, it was not a connection that was lost */

		if (!ret || ret == OCRE_PLATFORM_DOWNLOAD_CANCELED || sink->failed || !sink->size ||
		    retry == MAX_RETRIES) {
			if (ret) {
				ocre_error_set(error, problem.code, "%s", problem.text ? problem.text : "");
			}

			ocre_error_clear(&problem);
			return ret;
		}

		ocre_error_clear(&problem);
		sleep(RETRY_DELAY_SECONDS);
	}
}

int ocre_registry_get_part(struct ocre_registry *registry, const struct ocre_oci_descriptor *part, int fd,
			   struct ocre_error *error)
{
	int ret = -1;
	char hex[HEX_SIZE + 1];
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];
	const bool is_document = part->media == OCRE_OCI_MEDIA_MANIFEST || part->media == OCRE_OCI_MEDIA_INDEX;
	const bool is_layer = part->media == OCRE_OCI_MEDIA_TAR || part->media == OCRE_OCI_MEDIA_TAR_GZIP ||
			      part->media == OCRE_OCI_MEDIA_WASM;
	struct sink sink = {.fd = fd, .hash = ocre_platform_sha256_create()};

	if (part->size > SIZE_MAX) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The image is too large");
		ocre_platform_sha256_destroy(sink.hash);
		return -1;
	}

	if (!sink.hash) {
		return no_memory(error);
	}

	to_hex(part->digest, hex);
	sink.max_size = (size_t)part->size;

	for (size_t i = 0; i < registry->count; i++) {
		struct ocre_error problem = {0};
		struct server *server = &registry->servers[i];
		char *url = ocre_util_path("%s%s/sha256:%s", server->url, is_document ? "manifests" : "blobs", hex);

		ret = url ? get_part_from(registry, server, url, is_document ? accept_documents : NULL, part->size,
					  &sink, is_layer ? registry->options->messages : -1, &problem)
			  : no_memory(&problem);
		free(url);

		/* The next server goes on where this one has stopped, because it is the same content */

		if (!ret || !try_next(registry, i, ret, &problem, error)) {
			break;
		}
	}

	if (!ret) {
		ret = ocre_platform_sha256_finish(sink.hash, digest) ? no_memory(error)
		      : memcmp(digest, part->digest, sizeof(digest)) ? wrong_data(error)
								     : 0;
	}

	ocre_platform_sha256_destroy(sink.hash);

	return ret;
}

int ocre_registry_check_login(const char *host, const char *login, const struct ocre_registry_options *options,
			      struct ocre_error *error)
{
	int ret = -1;
	const struct demand demand = {.messages = -1};
	struct sink sink = {.fd = -1, .max_size = SIZE_MAX};
	struct ocre_registry *registry = create_registry(options, error);

	if (!registry) {
		return -1;
	}

	if (!add_server(registry, host, NULL, error)) {
		struct server *server = &registry->servers[0];

		/* This address only tells if the registry knows somebody */

		replace_text(&server->login, strdup(login));
		ret = server->login ? get_file(registry, server, server->url, &demand, &sink, error) : no_memory(error);
	}

	ocre_registry_close(registry);

	return ret ? -1 : 0;
}
