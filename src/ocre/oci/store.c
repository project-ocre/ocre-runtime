/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../util/directory.h"
#include "../util/file.h"
#include "../util/rm_rf.h"
#include "../util/string_array.h"
#include "digest.h"
#include "store.h"

#define IMAGE_PREFIX "sha256-"
#define LAYERS_DIR   "layers"
#define HEX_SIZE     (2 * OCRE_OCI_DIGEST_SIZE)

_Static_assert(OCRE_OCI_IMAGE_DIR_SIZE == sizeof(IMAGE_PREFIX) + HEX_SIZE, "the name of a directory fits");

void ocre_oci_store_get_dir(const uint8_t *digest, char *dir)
{
	int len = sprintf(dir, IMAGE_PREFIX);

	for (int i = 0; i < OCRE_OCI_DIGEST_SIZE; i++) {
		len += sprintf(dir + len, "%02x", digest[i]);
	}
}

static bool is_image_dir(const char *name)
{
	return !strncmp(name, IMAGE_PREFIX, strlen(IMAGE_PREFIX)) && strlen(name) == OCRE_OCI_IMAGE_DIR_SIZE - 1;
}

int ocre_oci_store_read_info(const char *images_dir, const char *dir, struct ocre_oci_info *info)
{
	size_t len;
	int ret = -1;

	memset(info, 0, sizeof(*info));

	char *path = ocre_util_path("%s/%s/info", images_dir, dir);
	if (!path) {
		errno = ENOMEM;
		return -1;
	}

	char *data = ocre_util_read_file(path, &len);
	if (data) {
		ret = ocre_oci_info_decode(data, len, info);
	}

	const int error = errno;

	free(data);
	free(path);
	errno = error;

	return ret;
}

/* Returns the names of all the files, or NULL on error. A file system does not always like it if something is removed
 * while a directory is read.
 */
static char **list_files(const char *path)
{
	const struct dirent *entry;
	size_t count = 0;
	char **names = calloc(1, sizeof(char *));

	DIR *dir = names ? opendir(path) : NULL;
	if (!dir) {
		const int error = names ? errno : ENOMEM;

		free(names);
		errno = error;
		return NULL;
	}

	while (names && (entry = readdir(dir))) {
		if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) {
			continue;
		}

		char **new_names = realloc(names, (count + 2) * sizeof(char *));

		if (new_names) {
			names = new_names;
			names[count] = strdup(entry->d_name);
			names[count + 1] = NULL;
		}

		if (!new_names || !names[count++]) {
			ocre_util_string_array_free(names);
			names = NULL;
		}
	}

	closedir(dir);

	if (!names) {
		errno = ENOMEM;
	}

	return names;
}

/* Returns 0 on success, and the first error otherwise */
static int remove_file(const char *dir, const char *name, int error)
{
	char *path = ocre_util_path("%s/%s", dir, name);
	const int rc = path ? ocre_util_rm_rf(path) : -1;

	if (rc && !error) {
		error = path ? errno : ENOMEM;
	}

	free(path);

	return error;
}

/* Add the layers of an image to the array */
static int add_layers(char ***used, char **layers)
{
	const size_t used_size = ocre_util_string_array_size((const char **)*used);
	const size_t size = ocre_util_string_array_size((const char **)layers);

	if (!size) {
		return 0;
	}

	char **new_used = realloc(*used, (used_size + size) * sizeof(char *));
	if (!new_used) {
		return -1;
	}

	*used = new_used;

	/* The first array has a NULL at its end, which goes away */

	for (size_t i = 0; i < size; i++) {
		new_used[used_size - 1 + i] = layers[i];
	}

	/* They belong to the new array now */

	layers[0] = NULL;

	return 0;
}

static int clean_layers(const char *images_dir, char **used)
{
	char hex[HEX_SIZE + 1];
	int error = 0;

	char *path = ocre_util_path("%s/" LAYERS_DIR, images_dir);
	if (!path) {
		return ENOMEM;
	}

	char **names = list_files(path);
	if (!names) {
		/* It is only created with the first image */

		error = errno == ENOENT ? 0 : errno;
	}

	for (size_t i = 0; names && names[i]; i++) {
		/* Without the ".gz" */

		snprintf(hex, sizeof(hex), "%s", names[i]);

		if (!ocre_util_string_array_lookup((const char **)used, hex)) {
			error = remove_file(path, names[i], error);
		}
	}

	ocre_util_string_array_free(names);
	free(path);

	return error;
}

int ocre_oci_store_clean(const char *images_dir, bool hidden)
{
	struct ocre_oci_info info;
	bool is_complete = true;
	int error = 0;

	char **used = calloc(1, sizeof(char *));
	char **names = used ? list_files(images_dir) : NULL;

	if (!names) {
		error = used ? errno : ENOMEM;
		free(used);
		errno = error;
		return -1;
	}

	for (size_t i = 0; names[i]; i++) {
		if (names[i][0] == '.') {
			error = hidden ? remove_file(images_dir, names[i], error) : error;
			continue;
		}

		if (!is_image_dir(names[i])) {
			continue;
		}

		if (ocre_oci_store_read_info(images_dir, names[i], &info)) {
			if (errno == ENOENT) {
				error = remove_file(images_dir, names[i], error);
			} else {
				error = error ? error : errno;
				is_complete = false;
			}
		} else if (add_layers(&used, info.layers)) {
			error = error ? error : ENOMEM;
			is_complete = false;
		}

		ocre_oci_info_clear(&info);
	}

	if (is_complete) {
		const int layers_error = clean_layers(images_dir, used);

		error = error ? error : layers_error;
	}

	ocre_util_string_array_free(names);
	ocre_util_string_array_free(used);
	errno = error;

	return error ? -1 : 0;
}
