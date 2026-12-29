/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../util/directory.h"
#include "../util/file.h"
#include "digest.h"
#include "names.h"

#define NAMES_FILE "names"

/* Returns the text of the file, to be freed. It is empty before the first image. */
static char *read_names(const char *images_dir)
{
	size_t len;

	char *path = ocre_util_path("%s/" NAMES_FILE, images_dir);
	if (!path) {
		errno = ENOMEM;
		return NULL;
	}

	char *text = ocre_util_read_file(path, &len);
	if (!text && errno == ENOENT) {
		text = calloc(1, 1);
	}

	const int error = errno;

	free(path);
	errno = error;

	return text;
}

/* Take the next line apart. Returns false at the end. A line that is not valid is left out. */
static bool next_name(char **text, const char **name, uint8_t *digest)
{
	while (**text) {
		char *line = *text;
		const size_t len = strcspn(line, "\n");

		*text += len + (line[len] == '\n');
		line[len] = '\0';

		char *separator = strchr(line, '=');
		if (separator && separator != line && !ocre_oci_digest_parse(separator + 1, digest)) {
			*separator = '\0';
			*name = line;
			return true;
		}
	}

	return false;
}

int ocre_oci_names_list(const char *images_dir, int (*callback)(void *arg, const char *name, const uint8_t *digest),
			void *arg)
{
	int ret = 0;
	const char *name;
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];

	char *text = read_names(images_dir);
	if (!text) {
		return -1;
	}

	char *rest = text;

	while (!ret && next_name(&rest, &name, digest)) {
		ret = callback(arg, name, digest);
	}

	const int error = errno;

	free(text);
	errno = error;

	return ret;
}

struct search {
	const char *name;
	uint8_t *digest;
};

static int compare_name(void *arg, const char *name, const uint8_t *digest)
{
	struct search *search = arg;

	if (strcmp(name, search->name)) {
		return 0;
	}

	memcpy(search->digest, digest, OCRE_OCI_DIGEST_SIZE);

	return 1;
}

int ocre_oci_names_find(const char *images_dir, const char *name, uint8_t *digest)
{
	struct search search = {.name = name, .digest = digest};
	const int found = ocre_oci_names_list(images_dir, compare_name, &search);

	return found < 0 ? -1 : !found;
}

static size_t put_name(char *text, const char *name, const uint8_t *digest)
{
	size_t len = sprintf(text, "%s=sha256:", name);

	for (int i = 0; i < OCRE_OCI_DIGEST_SIZE; i++) {
		len += sprintf(text + len, "%02x", digest[i]);
	}

	text[len++] = '\n';

	return len;
}

int ocre_oci_names_set(const char *images_dir, const char *name, const uint8_t *digest)
{
	const char *old_name;
	uint8_t old_digest[OCRE_OCI_DIGEST_SIZE];
	bool found = false;
	size_t len = 0;

	/* They would become another line, or another name */

	if (!*name || strpbrk(name, "=\n")) {
		errno = EINVAL;
		return -1;
	}

	char *text = read_names(images_dir);
	if (!text) {
		return -1;
	}

	/* The lines that stay are not longer than before, and there is at most one more */

	char *new_text = malloc(strlen(text) + 1 + strlen(name) + strlen("=") + OCRE_OCI_DIGEST_TEXT_SIZE + 2);
	if (!new_text) {
		free(text);
		errno = ENOMEM;
		return -1;
	}

	char *rest = text;

	while (next_name(&rest, &old_name, old_digest)) {
		if (strcmp(old_name, name)) {
			len += put_name(new_text + len, old_name, old_digest);
		} else {
			found = true;
		}
	}

	if (digest) {
		len += put_name(new_text + len, name, digest);
	}

	int ret = 1;

	if (digest || found) {
		ret = ocre_util_replace_file(images_dir, NAMES_FILE, new_text, len);
	}

	const int error = errno;

	free(new_text);
	free(text);
	errno = error;

	return ret;
}
