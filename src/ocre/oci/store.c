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
#include <sys/stat.h>
#include <unistd.h>

#include <ocre/error.h>

#include "../util/directory.h"
#include "../util/file.h"
#include "../util/rm_rf.h"
#include "../util/string_array.h"
#include "digest.h"
#include "names.h"
#include "reference.h"
#include "store.h"

#define IMAGE_PREFIX "sha256-"
#define LAYERS_DIR   "layers"
#define HEX_SIZE     (2 * OCRE_OCI_DIGEST_SIZE)

/* The user can leave out the rest of a digest */
#define MIN_HEX_SIZE 12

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

	while (names && (errno = 0, entry = readdir(dir))) {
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

	/* A part of the names would seem to be all of them */

	const int error = names ? errno : ENOMEM;

	closedir(dir);

	if (error) {
		ocre_util_string_array_free(names);
		errno = error;
		return NULL;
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
		if (!ocre_util_string_array_lookup((const char **)used, names[i])) {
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
				/* It could need any layer, so they all stay until somebody removes it. If it is
				 * damaged, the list of the images says so.
				 */

				error = error || errno == EINVAL ? error : errno;
				is_complete = false;
			}
		} else if (add_layers(&used, info.layers) || add_layers(&used, info.compressed)) {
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

struct listing {
	const char *images_dir;
	int (*callback)(void *arg, const struct ocre_oci_image *image);
	void *arg;
	int error; /* The first one */
};

static int list_image(struct listing *listing, const char *name, const uint8_t *digest)
{
	char dir[OCRE_OCI_IMAGE_DIR_SIZE];
	struct ocre_oci_info info;
	struct ocre_oci_image image = {.name = name, .digest = digest, .info = &info};
	int ret = 0;

	ocre_oci_store_get_dir(digest, dir);

	if (ocre_oci_store_read_info(listing->images_dir, dir, &info)) {
		if (errno == ENOENT) {
			return 0;
		}

		image.info = NULL;
		image.error = errno;
	}

	ret = listing->callback(listing->arg, &image);

	ocre_oci_info_clear(&info);

	return ret;
}

static int list_name(void *arg, const char *name, const uint8_t *digest)
{
	return list_image(arg, name, digest);
}

/* The name of a directory is "sha256-", and the text of a digest is "sha256:" */
static int parse_dir(const char *dir, uint8_t *digest)
{
	char text[OCRE_OCI_IMAGE_DIR_SIZE];

	if (!is_image_dir(dir)) {
		return -1;
	}

	memcpy(text, dir, sizeof(text));
	text[strlen("sha256")] = ':';

	return ocre_oci_digest_parse(text, digest);
}

int ocre_oci_store_list(const char *images_dir, int (*callback)(void *arg, const struct ocre_oci_image *image),
			void *arg)
{
	struct listing listing = {.images_dir = images_dir, .callback = callback, .arg = arg};
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];

	int ret = ocre_oci_names_list(images_dir, list_name, &listing);
	if (ret) {
		return ret;
	}

	char **dirs = list_files(images_dir);
	if (!dirs) {
		return -1;
	}

	for (size_t i = 0; !ret && dirs[i]; i++) {
		if (parse_dir(dirs[i], digest)) {
			continue;
		}

		const int has_name = ocre_oci_store_has_name(images_dir, digest, NULL);

		if (has_name < 0) {
			listing.error = listing.error ? listing.error : errno;
		} else if (!has_name) {
			ret = list_image(&listing, NULL, digest);
		}
	}

	ocre_util_string_array_free(dirs);

	if (!ret && listing.error) {
		errno = listing.error;
		ret = -1;
	}

	return ret;
}

static int not_found(const char *text, struct ocre_error *error)
{
	ocre_error_set(error, OCRE_ERROR_NOT_FOUND, "Image '%.512s' does not exist", text);

	return -1;
}

static int not_read(struct ocre_error *error)
{
	ocre_error_set(error, OCRE_ERROR_FAILED, "The images cannot be read: %s", strerror(errno));

	return -1;
}

static int no_memory(struct ocre_error *error)
{
	ocre_error_set(error, OCRE_ERROR_FAILED, "There is not enough memory");

	return -1;
}

/* Returns 1 if there is this image, 0 if not, or negative on error */
static int exists(const char *images_dir, const char *dir)
{
	struct stat st;

	char *path = ocre_util_path("%s/%s/info", images_dir, dir);
	if (!path) {
		errno = ENOMEM;
		return -1;
	}

	const int rc = stat(path, &st);
	const int error = errno;

	free(path);
	errno = error;

	return !rc ? 1 : error == ENOENT || error == ENOTDIR ? 0 : -1;
}

/* A digest that is not complete can fit to more than one image */
static int find_digest(const char *images_dir, const char *text, uint8_t *digest, struct ocre_error *error)
{
	const char *hex = text + strlen("sha256:");
	const size_t len = strlen(hex);
	size_t count = 0;
	int rc = 0;

	if (len < MIN_HEX_SIZE || len > HEX_SIZE || strspn(hex, "0123456789abcdef") != len) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "'%.256s' is not a digest. It is 'sha256:' and at least the first %d of 64 digits", text,
			       MIN_HEX_SIZE);
		return -1;
	}

	char **dirs = list_files(images_dir);
	if (!dirs) {
		return not_read(error);
	}

	for (size_t i = 0; rc >= 0 && dirs[i]; i++) {
		if (is_image_dir(dirs[i]) && !strncmp(dirs[i] + strlen(IMAGE_PREFIX), hex, len)) {
			rc = exists(images_dir, dirs[i]);
			count += rc > 0 && !parse_dir(dirs[i], digest);
		}
	}

	if (rc < 0) {
		not_read(error);
	}

	ocre_util_string_array_free(dirs);

	if (rc < 0 || count == 1) {
		return rc < 0 ? -1 : 0;
	}

	if (!count) {
		return not_found(text, error);
	}

	ocre_error_set(error, OCRE_ERROR_FAILED, "There are %zu images whose digest begins with '%.256s'", count, text);

	return -1;
}

/* Returns 1 if there is an image with this complete name, 0 if not, or negative on error */
static int find_name(const char *images_dir, const char *name, uint8_t *digest)
{
	char dir[OCRE_OCI_IMAGE_DIR_SIZE];
	const int rc = ocre_oci_names_find(images_dir, name, digest);

	if (rc) {
		return rc < 0 ? -1 : 0;
	}

	ocre_oci_store_get_dir(digest, dir);

	return exists(images_dir, dir);
}

/* Docker and Podman complete a local name when they write a file */
static int find_other_names(const char *images_dir, const char *name, uint8_t *digest, char **found,
			    struct ocre_error *error)
{
	char *docker = ocre_util_path("docker.io/library/%s", name);
	char *podman = ocre_util_path("localhost/%s", name);
	int ret = -1;

	if (!docker || !podman) {
		no_memory(error);
	} else {
		uint8_t other_digest[OCRE_OCI_DIGEST_SIZE];
		const int has_docker = find_name(images_dir, docker, digest);
		const int has_podman = has_docker < 0 ? -1 : find_name(images_dir, podman, other_digest);

		if (has_podman < 0) {
			not_read(error);
		} else if (has_docker && has_podman) {
			ocre_error_set(error, OCRE_ERROR_FAILED,
				       "'%.512s' can be '%.512s' or '%.512s'. Write the complete name", name, docker,
				       podman);
		} else if (!has_docker && !has_podman) {
			not_found(name, error);
		} else {
			if (has_podman) {
				memcpy(digest, other_digest, sizeof(other_digest));
			}

			*found = has_podman ? podman : docker;
			ret = 0;
		}
	}

	if (docker != *found) {
		free(docker);
	}

	if (podman != *found) {
		free(podman);
	}

	return ret;
}

int ocre_oci_store_find_exact(const char *images_dir, const char *text, uint8_t *digest, char **name,
			      struct ocre_error *error)
{
	struct ocre_oci_reference reference;

	if (name) {
		*name = NULL;
	}

	if (!strncmp(text, "sha256:", strlen("sha256:"))) {
		return 0;
	}

	if (ocre_oci_reference_parse(text, &reference, error)) {
		return -1;
	}

	const bool has_digest = reference.digest;

	ocre_oci_reference_free(&reference);

	if (has_digest) {
		return 0;
	}

	char *complete = ocre_oci_reference_get_name(text, error);

	if (!complete) {
		return -1;
	}

	int rc = find_name(images_dir, complete, digest);

	if (rc < 0) {
		rc = not_read(error);
	}

	if (rc > 0 && name) {
		*name = complete;
	} else {
		free(complete);
	}

	return rc;
}

int ocre_oci_store_find(const char *images_dir, const char *text, uint8_t *digest, char **name,
			struct ocre_error *error)
{
	struct ocre_oci_reference reference;
	char *found = NULL;
	int ret;

	if (name) {
		*name = NULL;
	}

	if (!strncmp(text, "sha256:", strlen("sha256:"))) {
		return find_digest(images_dir, text, digest, error);
	}

	if (ocre_oci_reference_parse(text, &reference, error)) {
		return -1;
	}

	if (reference.digest) {
		ret = find_digest(images_dir, reference.digest, digest, error);
	} else {
		char *complete = ocre_oci_reference_get_name(text, error);
		const int rc = complete ? find_name(images_dir, complete, digest) : -1;

		if (rc > 0) {
			found = complete;
			ret = 0;
		} else if (rc < 0) {
			ret = complete ? not_read(error) : -1;
		} else if (reference.host || !strncmp(reference.path, "localhost/", strlen("localhost/"))) {
			ret = not_found(complete, error);
		} else {
			ret = find_other_names(images_dir, complete, digest, &found, error);
		}

		if (found != complete) {
			free(complete);
		}
	}

	ocre_oci_reference_free(&reference);

	if (name) {
		*name = found;
	} else {
		free(found);
	}

	return ret;
}

struct other_name {
	const uint8_t *digest;
	const char *name;
};

static int is_other_name(void *arg, const char *name, const uint8_t *digest)
{
	const struct other_name *other = arg;

	return !memcmp(digest, other->digest, OCRE_OCI_DIGEST_SIZE) && (!other->name || strcmp(name, other->name));
}

int ocre_oci_store_has_name(const char *images_dir, const uint8_t *digest, const char *name)
{
	struct other_name other = {.digest = digest, .name = name};

	return ocre_oci_names_list(images_dir, is_other_name, &other);
}

static int copy_name(void *arg, const char *name, const uint8_t *digest)
{
	struct other_name *other = arg;

	if (!is_other_name(arg, name, digest)) {
		return 0;
	}

	other->name = strdup(name);

	return other->name ? 1 : -1;
}

/* Remove all the names. If the power is lost, some are gone, and the image is still complete. */
static int remove_names(const char *images_dir, const uint8_t *digest)
{
	for (;;) {
		struct other_name other = {.digest = digest};
		int rc = ocre_oci_names_list(images_dir, copy_name, &other);

		if (rc <= 0) {
			return rc;
		}

		rc = ocre_oci_names_set(images_dir, other.name, NULL);

		const int error = errno;

		free((char *)other.name);
		errno = error;

		if (rc) {
			return -1;
		}
	}
}

int ocre_oci_store_remove(const char *images_dir, const uint8_t *digest, const char *name)
{
	char dir[OCRE_OCI_IMAGE_DIR_SIZE];

	if (name ? ocre_oci_names_set(images_dir, name, NULL) < 0 : remove_names(images_dir, digest)) {
		return -1;
	}

	const int has_name = ocre_oci_store_has_name(images_dir, digest, NULL);
	if (has_name) {
		return has_name < 0 ? -1 : 0;
	}

	/* Without this file, it is not an image. The rest can also be removed at the next start. */

	ocre_oci_store_get_dir(digest, dir);

	char *path = ocre_util_path("%s/%s/info", images_dir, dir);
	if (!path) {
		errno = ENOMEM;
		return -1;
	}

	const int rc = unlink(path);
	const int error = errno;

	free(path);
	errno = error;

	return rc && error != ENOENT ? -1 : ocre_oci_store_clean(images_dir, false);
}
