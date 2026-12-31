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
#include <ocre/local_host.h>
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

/* For the answer with a token, and for the one that tells if a login is right, which nobody reads */
#define MAX_TOKEN_SIZE	    (64 * 1024)

/* A document usually has less than 2 KB. The memory of a small device can be in many pieces, so only take more if it is
 * necessary.
 */
#define FIRST_TEXT_SIZE	    1024

/* What a registry can tell the user in one download */
#define MAX_WARNINGS	    8
#define MAX_WARNING_SIZE    512

/* A longer time to wait is not possible, or not meant for people */
#define MAX_RETRY_AFTER	    (24 * 60 * 60)

/* A registry can cut the list of what belongs to an image into pages */
#define MAX_PAGES	    8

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
	bool plain_http; /* The user allows http, also in the network */
};

struct ocre_registry {
	const struct ocre_oci_reference *reference;
	const struct ocre_registry_options *options;
	struct ocre_platform_downloads *downloads;
	struct server servers[2]; /* The mirror comes first */
	size_t count;
	char *warnings[MAX_WARNINGS]; /* What the user knows already */
	size_t warnings_count;
};

/* Where the data goes: a file, a text, or nowhere */
struct sink {
	int fd; /* Or negative */
	bool is_text;
	char *text;	 /* NULL as long as nothing has arrived */
	size_t capacity; /* The memory of the text */
	size_t max_size;
	size_t size; /* What has arrived */
	struct ocre_platform_sha256 *hash;
	bool failed; /* Because of us, so there is no reason to try it again */
	int status;  /* The last one, or 0 if there was no answer */
	char *next;  /* Where a list goes on, as the registry has written it, or NULL */
};

/* One request, with the headers of its answer that are important */
struct exchange {
	struct ocre_registry *registry;
	struct sink *sink;
	struct ocre_error *error;
	int status;
	bool from_registry; /* And not from another server, to which it has redirected us */
	size_t skip;	    /* What is already there, but the server sends it again */
	char *challenge;
	char *location;
	char *next;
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

/* Tell something to the user, but only once. A registry sends the same with each part of an image. */
static void warn(struct ocre_registry *registry, const char *text)
{
	for (size_t i = 0; i < registry->warnings_count; i++) {
		if (!strcmp(registry->warnings[i], text)) {
			return;
		}
	}

	char *copy = registry->warnings_count < MAX_WARNINGS ? strdup(text) : NULL;

	if (copy) {
		registry->warnings[registry->warnings_count++] = copy;
		registry->options->warning(registry->options->arg, text);
	}
}

/* The specification asks to show it: Warning: 299 - "The text". It comes from the server, so it must not do anything in
 * the terminal.
 */
static void show_warning(struct ocre_registry *registry, const char *value)
{
	const char *start = strchr(value, '"');
	const char *end = strrchr(value, '"');

	if (!registry->options->warning || strncmp(value, "299 ", strlen("299 ")) || !start || end == start) {
		return;
	}

	char *text = malloc((size_t)(end - start));
	size_t size = 0;

	if (!text) {
		return;
	}

	for (const char *in = start + 1; in < end; in++) {
		in += *in == '\\' && in + 1 < end ? 1 : 0;
		text[size++] = *in;
	}

	if (size > MAX_WARNING_SIZE) {
		/* Not in the middle of a character */

		for (size = MAX_WARNING_SIZE; size && ((unsigned char)text[size] & 0xc0) == 0x80; size--) {
		}
	}

	text[size] = '\0';

	if (ocre_oci_is_text(text, size)) {
		warn(registry, text);
	}

	free(text);
}

/* The seconds to wait. It can also be a date, or not make sense. Then this is 0. */
static unsigned long read_retry_after(const char *value)
{
	const unsigned long seconds = ocre_oci_is_digit(*value) ? strtoul(value, NULL, 10) : 0;

	return seconds <= MAX_RETRY_AFTER ? seconds : 0;
}

/* Find the address of the next page: Link: </v2/user/hello/referrers/sha256:1234?last=5678>; rel="next". Returns a text
 * to be freed, or NULL.
 */
static char *find_next_page(const char *value)
{
	const char *end;

	for (const char *start = strchr(value, '<'); start && (end = strchr(start, '>')); start = strchr(end, '<')) {
		const char *relation = strstr(end, "rel=");

		if (relation && relation < end + strcspn(end, ",")) {
			relation += strlen("rel=");
			relation += *relation == '"' ? 1 : 0;

			if (!strncasecmp(relation, "next", strlen("next"))) {
				return strndup(start + 1, (size_t)(end - start - 1));
			}
		}
	}

	return NULL;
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
		exchange->retry_after = read_retry_after(value);
	} else if (!strcasecmp(name, "Link")) {
		replace_text(&exchange->next, find_next_page(value));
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

/* Make room for more, and for a zero after it */
static int grow_text(struct sink *sink, size_t size)
{
	const size_t needed = sink->size + size + 1;
	size_t capacity = sink->capacity ? sink->capacity : FIRST_TEXT_SIZE;

	if (needed <= sink->capacity) {
		return 0;
	}

	while (capacity < needed) {
		capacity *= 2;
	}

	/* One that is too large was already refused */

	capacity = capacity < sink->max_size + 1 ? capacity : sink->max_size + 1;

	char *text = realloc(sink->text, capacity);

	if (!text) {
		return -1;
	}

	sink->text = text;
	sink->capacity = capacity;

	return 0;
}

/* Everything has arrived. Returns the text, which has only the memory that it needs, or NULL if there is not enough.
 * The sink does not have it anymore.
 */
static char *take_text(struct sink *sink)
{
	char *text = realloc(sink->text, sink->size + 1);

	text = text ? text : sink->text;
	sink->text = NULL;

	if (text) {
		text[sink->size] = '\0';
	}

	return text;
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

	if (sink->is_text) {
		if (grow_text(sink, size)) {
			sink->failed = true;
			return no_memory(exchange->error);
		}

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
	replace_text(&exchange->next, NULL);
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

		exchange->from_registry = same;
		ret = send_request(exchange, current, same ? server->authorization : NULL,
				   same ? server->settings.certificates : NULL, !same, demand, error);

		/* From another server, all the redirections were already followed */

		if (ret || !same || !exchange->location) {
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

/* On the same computer, nobody can listen. After the host, there can be a port, or the rest of a URL. An address of
 * IPv6 has brackets.
 */
static bool is_local(const char *host)
{
	char name[OCRE_LOCAL_HOST_SIZE];
	const bool brackets = *host == '[';
	const char *start = host + (brackets ? 1 : 0);
	const size_t len = strcspn(start, brackets ? "]" : ":/?#");

	if (len >= sizeof(name)) {
		return false;
	}

	memcpy(name, start, len);
	name[len] = '\0';

	return ocre_is_local_host(name);
}

/* If nobody in the network can read what is sent to this URL, or the user has allowed it. That the registry itself is
 * on this computer says nothing about another server.
 */
static bool is_private_url(const struct server *server, const char *url)
{
	const char *host = strstr(url, "://");

	if (is_https(url)) {
		return true;
	}

	if (is_https(server->url) || !host) {
		return false;
	}

	host += strlen("://");

	/* In "http://localhost:x@other/", the server is not localhost */

	return server->plain_http || (is_local(host) && !memchr(host, '@', strcspn(host, "/?#")));
}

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
static void refuse(const struct ocre_registry *registry, const struct server *server, struct ocre_error *error)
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

	if ((status == 401 || status == 403) && exchange->from_registry) {
		refuse(exchange->registry, server, error);
	} else if (status == 416 && is_part) {
		/* We only ask for the rest of a part if something is missing */

		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "The registry has another size for a part of the image than its manifest");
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
	struct sink sink = {.is_text = true, .max_size = MAX_TOKEN_SIZE};
	struct exchange exchange = {.registry = registry, .sink = &sink, .from_registry = true};
	char *url = make_token_url(server, challenge);
	char *login = server->login ? ocre_util_path("Authorization: Basic %s", server->login) : NULL;

	if (server->login && !login) {
		no_memory(error);
	} else if (!url) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The registry does not tell where to get a token");
	} else if (!is_private_url(server, url)) {
		/* The password would be visible in the network */

		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "The registry wants the login without encryption, which is not allowed");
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
			replace_text(&server->authorization,
				     sink.size ? make_token_header(sink.text, sink.size) : NULL);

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
		refuse(registry, server, error);
		return -1;
	}

	replace_text(&server->authorization, ocre_util_path("Authorization: Basic %s", server->login));

	return server->authorization ? 0 : no_memory(error);
}

/* Get a file from a server. The first answer often only tells how to get a token, and a token can also be too old. Only
 * the registry itself can ask for this: another server, to which it has redirected us, would tell us to send the
 * password to where it wants.
 */
static int get_file(struct ocre_registry *registry, struct server *server, const char *url, const struct demand *demand,
		    struct sink *sink, struct ocre_error *error)
{
	struct exchange exchange = {.registry = registry, .sink = sink};
	int ret = request_from(&exchange, server, url, demand, error);

	if (!ret && exchange.status == 401 && exchange.from_registry && exchange.challenge) {
		ret = authorize(registry, server, exchange.challenge, error);
		ret = ret ? ret : request_from(&exchange, server, url, demand, error);
	}

	if (!ret && exchange.status != 200 && exchange.status != 206) {
		explain_status(&exchange, server, demand->is_part, error);

		/* The connection works, so it would be the same the next time */

		sink->failed = true;
		ret = -1;
	}

	sink->status = exchange.status;
	replace_text(&sink->next, ret ? NULL : exchange.next);
	exchange.next = ret ? exchange.next : NULL;
	clear_exchange(&exchange);

	return ret;
}

/* Open and close */

/* A file with logins that is not valid is not used, and then the registry only says that there is no such image */
static char *find_login(struct ocre_registry *registry, const char *host)
{
	struct ocre_error problem = {0};
	char *login = ocre_registry_login_find(registry->options->workdir, host, &problem);

	if (problem.text && registry->options->warning) {
		warn(registry, problem.text);
	}

	ocre_error_clear(&problem);

	return login;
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

	server->plain_http = options->plain_http || server->settings.plain_http;

	const bool http = server->plain_http || (is_local(host) && !server->settings.certificates);

	server->host = strdup(host);
	server->path = path ? strdup(path) : NULL;
	server->url =
		ocre_util_path("%s://%s/v2/%s%s", http ? "http" : "https",
			       strcmp(host, DOCKER_HUB) ? host : DOCKER_HUB_SERVER, path ? path : "", path ? "/" : "");
	server->login = find_login(registry, host);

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

	for (size_t i = 0; i < registry->warnings_count; i++) {
		free(registry->warnings[i]);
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

/* Tell if it can work the next time. A layer can be large, so it goes on after the connection was lost. A new
 * connection can also fail, because the network is still away. But a server that is too slow has already had enough
 * time.
 */
static bool can_retry(int ret, const struct sink *sink, int retry)
{
	return ret != OCRE_PLATFORM_DOWNLOAD_CANCELED && ret != OCRE_PLATFORM_DOWNLOAD_TOO_SLOW && !sink->failed &&
	       retry < MAX_RETRIES && (ret == OCRE_PLATFORM_DOWNLOAD_LOST || sink->size || retry);
}

/* Get a document with an unknown size. It is small, so after a lost connection it starts at the beginning. The error
 * must not be NULL, and only tells why the last request failed.
 */
static int get_document(struct ocre_registry *registry, struct server *server, const char *url, struct sink *sink,
			struct ocre_error *error)
{
	const struct demand demand = {.accept = accept_documents, .messages = -1};

	for (int retry = 0;; retry++) {
		*sink = (struct sink){.is_text = true, .max_size = OCRE_OCI_MAX_DOCUMENT_SIZE};

		const int ret = get_file(registry, server, url, &demand, sink, error);

		if (!ret || !can_retry(ret, sink, retry)) {
			return ret;
		}

		free(sink->text);
		free(sink->next);
		ocre_error_clear(error);
		sleep(RETRY_DELAY_SECONDS);
	}
}

static int hash_text(const struct sink *sink, uint8_t digest[OCRE_OCI_DIGEST_SIZE])
{
	struct ocre_platform_sha256 *hash = ocre_platform_sha256_create();
	const int ret = !hash || (sink->size && ocre_platform_sha256_update(hash, sink->text, sink->size)) ||
					ocre_platform_sha256_finish(hash, digest)
				? -1
				: 0;

	ocre_platform_sha256_destroy(hash);

	return ret;
}

static int get_image_from(struct ocre_registry *registry, struct server *server, struct ocre_oci_descriptor *descriptor,
			  char **text, struct ocre_error *error)
{
	int ret;
	const struct ocre_oci_reference *reference = registry->reference;
	char *url =
		ocre_util_path("%smanifests/%s", server->url, reference->digest ? reference->digest : reference->tag);
	struct sink sink = {0};

	*text = NULL;
	ret = url ? get_document(registry, server, url, &sink, error) : no_memory(error);

	if (!ret && hash_text(&sink, descriptor->digest)) {
		ret = no_memory(error);
	}

	if (!ret && reference->digest) {
		uint8_t expected[OCRE_OCI_DIGEST_SIZE];

		ret = ocre_oci_digest_parse(reference->digest, expected) ||
				      memcmp(expected, descriptor->digest, sizeof(expected))
			      ? wrong_data(error)
			      : 0;
	}

	free(url);
	free(sink.next);

	if (ret) {
		free(sink.text);
		return ret;
	}

	*text = take_text(&sink);

	if (!*text) {
		return no_memory(error);
	}

	descriptor->size = sink.size;
	descriptor->media = get_media(*text, sink.size);

	return 0;
}

/* Something between us and a mirror can answer with a page for a browser */
static bool is_image(const struct ocre_oci_descriptor *descriptor, const char *text)
{
	struct ocre_oci_index index;
	struct ocre_oci_manifest manifest;

	if (descriptor->media == OCRE_OCI_MEDIA_INDEX) {
		const bool valid = !ocre_oci_index_parse(text, (size_t)descriptor->size, &index, NULL);

		ocre_oci_index_free(&index);

		return valid;
	}

	const bool valid = !ocre_oci_manifest_parse(text, (size_t)descriptor->size, &manifest, NULL);

	if (valid) {
		ocre_oci_manifest_free(&manifest);
	}

	return valid;
}

int ocre_registry_get_image(struct ocre_registry *registry, struct ocre_oci_descriptor *descriptor, char **text,
			    struct ocre_error *error)
{
	int ret = -1;

	for (size_t i = 0; i < registry->count; i++) {
		struct ocre_error problem = {0};

		ret = get_image_from(registry, &registry->servers[i], descriptor, text, &problem);

		/* If the registry itself sends something else, whoever reads it tells what is wrong */

		if (!ret && i + 1 < registry->count && !is_image(descriptor, *text)) {
			replace_text(text, NULL);
			continue;
		}

		if (!ret || !try_next(registry, i, ret, &problem, error)) {
			break;
		}
	}

	return ret;
}

/* Signatures */

#ifdef OCRE_PLATFORM_HAS_ECDSA

/* The list that is made from the pages of a registry. It only has the signatures. */
struct list {
	char *text; /* NULL if there is none */
	size_t size;
	size_t count;
};

static int add_text(struct list *list, const char *text, size_t size)
{
	char *longer = realloc(list->text, list->size + size + 1);

	if (!longer) {
		return -1;
	}

	memcpy(longer + list->size, text, size);
	list->text = longer;
	list->size += size;
	longer[list->size] = '\0';

	return 0;
}

/* Other things also belong to an image, such as a list of its parts, and not all registries can leave them out. So they
 * do not count for the maximum. A page that is not valid has no signatures.
 */
static int add_signatures(struct list *list, const char *text, size_t size)
{
	static const char start[] = "{\"schemaVersion\":2,\"manifests\":[";
	struct ocre_oci_json document;
	struct ocre_oci_json manifests;
	struct ocre_oci_json entry;
	struct ocre_oci_json type;
	struct ocre_oci_json_position position = {0};

	if (ocre_oci_json_parse(text, size, &document) || ocre_oci_json_get(&document, "manifests", &manifests) <= 0 ||
	    manifests.type != OCRE_OCI_JSON_ARRAY) {
		return 0;
	}

	while (list->count < OCRE_OCI_MAX_MANIFESTS && ocre_oci_json_next(&manifests, &position, NULL, &entry)) {
		if (entry.type != OCRE_OCI_JSON_OBJECT || ocre_oci_json_get(&entry, "artifactType", &type) <= 0 ||
		    type.type != OCRE_OCI_JSON_STRING || !ocre_oci_json_is(&type, OCRE_OCI_SIGNATURE_TYPE) ||
		    list->size + entry.size + strlen(start) + strlen("]}") > OCRE_OCI_MAX_DOCUMENT_SIZE) {
			continue;
		}

		if (add_text(list, list->count ? "," : start, list->count ? 1 : strlen(start)) ||
		    add_text(list, entry.text, entry.size)) {
			return -1;
		}

		list->count++;
	}

	return 0;
}

/* The complete address of the next page. NULL if it is on another server, or if there is not enough memory. */
static char *make_page_url(const struct server *server, const char *next)
{
	if (next[0] == '/' && next[1] != '/') {
		return ocre_util_path("%.*s%s", (int)get_origin_size(server->url), server->url, next);
	}

	return is_same_server(next, server->url) ? strdup(next) : NULL;
}

/* Add the signatures of one page. Then the URL is the one of the next page, or NULL. The status is 0 if this failed for
 * another reason than the answer.
 */
static int get_page(struct ocre_registry *registry, struct server *server, char **url, struct list *list, int *status,
		    struct ocre_error *error)
{
	struct sink sink = {0};
	int ret = *url ? get_document(registry, server, *url, &sink, error) : no_memory(error);

	*status = sink.status == 200 ? 0 : sink.status;

	if (!ret && sink.size && add_signatures(list, sink.text, sink.size)) {
		ret = no_memory(error);
	}

	replace_text(url, !ret && sink.next ? make_page_url(server, sink.next) : NULL);
	free(sink.next);
	free(sink.text);

	return ret;
}

/* Ask with the interface for this. Without an answer that has a list, the status tells why. */
static int get_referrers(struct ocre_registry *registry, struct server *server, const char *hex, struct list *list,
			 int *status, struct ocre_error *error)
{
	int ret = 0;
	char *type = encode_for_url(OCRE_OCI_SIGNATURE_TYPE);
	char *url = type ? ocre_util_path("%sreferrers/sha256:%s?artifactType=%s", server->url, hex, type) : NULL;

	free(type);

	for (int page = 0; !ret && (!page || url) && page < MAX_PAGES && list->count < OCRE_OCI_MAX_MANIFESTS; page++) {
		ret = get_page(registry, server, &url, list, status, error);
	}

	free(url);

	return ret;
}

static int find_signatures_at(struct ocre_registry *registry, struct server *server, const char *hex, bool needed,
			      struct list *list, struct ocre_error *error)
{
	int status = 0;
	struct ocre_error problem = {0};
	int ret = get_referrers(registry, server, hex, list, &status, &problem);

	/* An old registry does not know this question. Then whoever signs an image writes the list, with this tag. If
	 * the registry was old at that time, only this tag has it, so also ask if the signature is important.
	 */

	if (!list->count && (ret ? ret != OCRE_PLATFORM_DOWNLOAD_CANCELED && status : needed)) {
		char *url = ocre_util_path("%smanifests/sha256-%s", server->url, hex);

		ocre_error_clear(&problem);
		ret = get_page(registry, server, &url, list, &status, &problem);
		ret = problem.code == OCRE_ERROR_NOT_FOUND ? 0 : ret;
		free(url);
	}

	/* If only a later page is missing, there is already something to check */

	ret = list->count && ret != OCRE_PLATFORM_DOWNLOAD_CANCELED ? 0 : ret;

	if (ret) {
		ocre_error_set(error, problem.code, "%s", problem.text ? problem.text : "There is not enough memory");
	}

	ocre_error_clear(&problem);

	return ret;
}

int ocre_registry_find_signatures(struct ocre_registry *registry, const uint8_t digest[OCRE_OCI_DIGEST_SIZE],
				  bool needed, size_t *next, char **text, size_t *size, struct ocre_error *error)
{
	int ret = 0;
	bool other = true;
	char hex[HEX_SIZE + 1];
	struct list list = {0};

	to_hex(digest, hex);

	for (size_t i = *next; other; i++) {
		struct ocre_error problem = {0};

		ret = find_signatures_at(registry, &registry->servers[i], hex, needed, &list, &problem);

		/* A mirror can have the image without its signatures */

		other = ret ? try_next(registry, i, ret, &problem, error)
			    : !list.count && needed && i + 1 < registry->count;
		*next = ret != OCRE_PLATFORM_DOWNLOAD_CANCELED && i + 1 < registry->count ? i + 1 : 0;
	}

	if (!ret && list.count && add_text(&list, "]}", strlen("]}"))) {
		ret = no_memory(error);
	}

	if (ret || !list.count) {
		free(list.text);
		list = (struct list){0};
	}

	*text = list.text;
	*size = list.size;

	return ret;
}

#endif

/* Get all of a part, if necessary with several requests */
static int get_whole_part(struct ocre_registry *registry, struct server *server, const char *url, const char *accept,
			  uint64_t size, struct sink *sink, int messages, struct ocre_error *error)
{
	for (int retry = 0;; retry++) {
		struct ocre_error problem = {0};
		const struct demand demand = {
			.accept = accept, .offset = sink->size, .messages = messages, .is_part = true};

		sink->failed = false;

		int ret = get_file(registry, server, url, &demand, sink, &problem);

		if (!ret && sink->size < size) {
			ocre_error_set(&problem, OCRE_ERROR_FAILED,
				       "The answer of the server is not complete, or not valid");
			ret = OCRE_PLATFORM_DOWNLOAD_LOST;
		} else if (ret && ret != OCRE_PLATFORM_DOWNLOAD_CANCELED && !sink->failed && sink->size == size) {
			/* Only the end of the connection was not right. The digest tells if the data is. */

			ret = 0;
		}

		const bool again = ret && can_retry(ret, sink, retry);

		if (ret && !again) {
			ocre_error_set(error, problem.code, "%s",
				       problem.text ? problem.text : "There is not enough memory");
		}

		ocre_error_clear(&problem);

		if (!again) {
			return ret;
		}

		sleep(RETRY_DELAY_SECONDS);
	}
}

static int get_part_from(struct ocre_registry *registry, struct server *server, const struct ocre_oci_descriptor *part,
			 int fd, struct ocre_error *error)
{
	int ret = -1;
	char hex[HEX_SIZE + 1];
	const bool is_document = part->media == OCRE_OCI_MEDIA_MANIFEST || part->media == OCRE_OCI_MEDIA_INDEX;
	const bool is_layer = part->media == OCRE_OCI_MEDIA_TAR || part->media == OCRE_OCI_MEDIA_TAR_GZIP ||
			      part->media == OCRE_OCI_MEDIA_WASM;
	struct sink sink = {.fd = fd, .max_size = (size_t)part->size, .hash = ocre_platform_sha256_create()};

	to_hex(part->digest, hex);

	char *url = ocre_util_path("%s%s/sha256:%s", server->url, is_document ? "manifests" : "blobs", hex);

	if (!url || !sink.hash) {
		no_memory(error);
	} else {
		ret = get_whole_part(registry, server, url, is_document ? accept_documents : NULL, part->size, &sink,
				     is_layer ? registry->options->messages : -1, error);
	}

	if (!ret) {
		uint8_t digest[OCRE_OCI_DIGEST_SIZE];

		ret = ocre_platform_sha256_finish(sink.hash, digest) ? no_memory(error)
		      : memcmp(digest, part->digest, sizeof(digest)) ? wrong_data(error)
								     : 0;
	}

	ocre_platform_sha256_destroy(sink.hash);
	free(sink.next);
	free(url);

	return ret;
}

int ocre_registry_get_part(struct ocre_registry *registry, const struct ocre_oci_descriptor *part, int fd,
			   struct ocre_error *error)
{
	int ret = -1;

	if (part->size > SIZE_MAX) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The image is too large");
		return -1;
	}

	for (size_t i = 0; i < registry->count; i++) {
		struct ocre_error problem = {0};

		/* What the server before it has sent can be wrong, so begin again. The file cannot become too long,
		 * because no server can send more than the size of the part, and only all of it is a success.
		 */

		if (i && lseek(fd, 0, SEEK_SET)) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "The image cannot be stored: %s", strerror(errno));
			return -1;
		}

		ret = get_part_from(registry, &registry->servers[i], part, fd, &problem);

		if (!ret || !try_next(registry, i, ret, &problem, error)) {
			break;
		}
	}

	return ret;
}

int ocre_registry_check_login(const char *host, const char *login, const struct ocre_registry_options *options,
			      struct ocre_error *error)
{
	int ret = -1;
	const struct demand demand = {.messages = -1};
	struct sink sink = {.fd = -1, .max_size = MAX_TOKEN_SIZE};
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
	free(sink.next);

	return ret ? -1 : 0;
}
