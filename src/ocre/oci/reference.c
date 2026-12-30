/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/error.h>

#include "../util/directory.h"
#include "digest.h"
#include "reference.h"
#include "text.h"

/* The specification of the registries has these limits */

#define MAX_NAME_SIZE 255 /* The host and the path, with the '/' between them */
#define MAX_TAG_SIZE  128

#define MAX_SIZE      (MAX_NAME_SIZE + 1 + MAX_TAG_SIZE + 1 + OCRE_OCI_DIGEST_TEXT_SIZE)

static bool is_alphanumeric(char c)
{
	return ocre_oci_is_digit(c) || ocre_oci_is_lower(c) || ocre_oci_is_upper(c);
}

static bool is_port(const char *text)
{
	uint32_t port = 0;

	if (*text == '0') {
		return false;
	}

	for (; ocre_oci_is_digit(*text) && port <= UINT16_MAX; text++) {
		port = port * 10 + (*text - '0');
	}

	return !*text && port && port <= UINT16_MAX;
}

/* An address of IPv6 is in brackets. Only its characters are checked. Returns what follows, or NULL. */

static const char *skip_ipv6(const char *text)
{
	const size_t len = strspn(text, "0123456789abcdefABCDEF:");

	return len && text[len] == ']' ? text + len + 1 : NULL;
}

/* Parts of letters, digits and '-', with a dot between them. Returns what follows, or NULL. */

static const char *skip_host_name(const char *text)
{
	for (;;) {
		const char *start = text;

		while (is_alphanumeric(*text) || *text == '-') {
			text++;
		}

		if (text == start || *start == '-' || text[-1] == '-') {
			return NULL;
		}

		if (*text != '.') {
			return text;
		}

		text++;
	}
}

static bool is_host(const char *text)
{
	const char *end = text[0] == '[' ? skip_ipv6(text + 1) : skip_host_name(text);

	return end && (!*end || (*end == ':' && is_port(end + 1)));
}

/* Lowercase letters and digits. Between them, there can be '/', '.', '_', "__", or any number of '-'. */

static bool is_path(const char *text)
{
	for (;;) {
		const char *start = text;

		while (ocre_oci_is_digit(*text) || ocre_oci_is_lower(*text)) {
			text++;
		}

		if (text == start) {
			return false;
		}

		if (!*text) {
			return true;
		}

		if (*text == '-') {
			text += strspn(text, "-");
		} else if (*text == '/' || *text == '.') {
			text++;
		} else if (*text == '_') {
			text += text[1] == '_' ? 2 : 1;
		} else {
			return false;
		}
	}
}

static bool is_tag(const char *text)
{
	size_t len = 0;

	for (; text[len]; len++) {
		if (!is_alphanumeric(text[len]) && text[len] != '_' &&
		    (!len || (text[len] != '.' && text[len] != '-'))) {
			return false;
		}
	}

	return len && len <= MAX_TAG_SIZE;
}

/* The first part is a registry if it has a '.' or a ':'. Returns where it ends, or NULL. */

static char *find_host_end(char *text)
{
	char *slash = strchr(text, '/');
	const size_t len = strcspn(text, ".:");

	return slash && text + len < slash ? slash : NULL;
}

/* Cuts the copy into its parts. Returns why it is not valid, or NULL. */

static const char *parse(struct ocre_oci_reference *reference)
{
	char *text = reference->block;
	char *at = strchr(text, '@');

	if (at) {
		uint8_t digest[OCRE_OCI_DIGEST_SIZE];

		*at = '\0';
		reference->digest = at + 1;

		if (ocre_oci_digest_parse(reference->digest, digest)) {
			return "the digest has to be 'sha256:' and 64 of 0-9 and a-f";
		}
	}

	char *slash = find_host_end(text);

	if (slash) {
		*slash = '\0';
		reference->host = text;
		text = slash + 1;

		if (!is_host(reference->host)) {
			return "the first part is not the address of a registry";
		}
	}

	reference->path = text;

	char *colon = strchr(text, ':');

	if (colon) {
		*colon = '\0';
		reference->tag = colon + 1;

		if (!is_tag(reference->tag)) {
			return "the tag is not valid";
		}
	} else if (!at) {
		reference->tag = "latest";
	}

	const size_t host_size = reference->host ? strlen(reference->host) + 1 : 0;

	if (!is_path(text) || host_size + strlen(text) > MAX_NAME_SIZE) {
		return "it has to be like ghcr.io/user/hello:1.0, in lowercase letters";
	}

	return NULL;
}

int ocre_oci_reference_parse(const char *text, struct ocre_oci_reference *reference, struct ocre_error *error)
{
	*reference = (struct ocre_oci_reference){0};

	if (strlen(text) > MAX_SIZE) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The name of an image has at most %d characters", MAX_SIZE);
		return -1;
	}

	reference->block = strdup(text);
	if (!reference->block) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is not enough memory");
		return -1;
	}

	const char *problem = parse(reference);

	if (problem) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "'%s' is not a name of an image: %s", text, problem);
		goto failed;
	}

	if (reference->host && !strcmp(reference->host, "docker.io") && !strchr(reference->path, '/')) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "There is no 'docker.io/%s'. Its name is 'docker.io/library/%s'", reference->path,
			       reference->path);
		goto failed;
	}

	return 0;

failed:
	ocre_oci_reference_free(reference);

	return -1;
}

bool ocre_oci_reference_is_start(const char *text)
{
	char host[MAX_NAME_SIZE + 1];
	const size_t len = strcspn(text, "/");

	if (strlen(text) > MAX_NAME_SIZE || strcspn(text, ".:") >= len) {
		return false;
	}

	memcpy(host, text, len);
	host[len] = '\0';

	return is_host(host) && (!text[len] || is_path(text + len + 1));
}

void ocre_oci_reference_free(struct ocre_oci_reference *reference)
{
	free(reference->block);
	*reference = (struct ocre_oci_reference){0};
}

char *ocre_oci_reference_get_name(const char *text, struct ocre_error *error)
{
	struct ocre_oci_reference reference;

	if (ocre_oci_reference_parse(text, &reference, error)) {
		return NULL;
	}

	char *name = NULL;

	if (reference.digest) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "An image cannot get a name with a digest, such as '%.256s'",
			       text);
	} else if (!reference.host && !strcmp(reference.path, "sha256")) {
		/* Nobody could use it, because everybody would look for a digest */

		ocre_error_set(error, OCRE_ERROR_FAILED, "An image cannot get the name '%s', which is a digest", text);
	} else {
		name = ocre_util_path("%s%s%s:%s", reference.host ? reference.host : "", reference.host ? "/" : "",
				      reference.path, reference.tag);
		if (!name) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "There is not enough memory");
		}
	}

	ocre_oci_reference_free(&reference);

	return name;
}
