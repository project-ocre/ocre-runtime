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

#include <ocre/ocre.h>
#include <ocre/platform/config.h>
#include <ocre/platform/log.h>

#include "image.h"
#include "ocre.h"
#include "util/directory.h"
#include "util/sha256_file.h"

LOG_MODULE_REGISTER(image, CONFIG_OCRE_LOG_LEVEL);

/* Get the path of an image, or of the directory with all of them if name is NULL */
static char *get_path(const char *workdir, const char *name, struct ocre_error *error)
{
	char *path = ocre_util_path("%s/" OCRE_IMAGES_DIR "%s%s", workdir, name ? "/" : "", name ? name : "");
	if (!path) {
		LOG_ERR("Failed to allocate memory for image path");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
	}

	return path;
}

/* Returns 1 if this is not an image */
static int list_image(const char *workdir, const char *name,
		      void (*callback)(void *arg, const struct ocre_image *image), void *arg, struct ocre_error *error)
{
	struct stat st;
	char sha256[OCRE_SHA256_SIZE] = "";

	char *path = get_path(workdir, name, error);
	if (!path) {
		return -1;
	}

	int ret = stat(path, &st) || !S_ISREG(st.st_mode);
	if (!ret) {
		ocre_util_sha256_file(path, sha256);

		const struct ocre_image image = {.name = name, .size = st.st_size, .sha256 = sha256};

		callback(arg, &image);
	}

	free(path);

	return ret;
}

int ocre_image_list(const char *workdir, const char *name, void (*callback)(void *arg, const struct ocre_image *image),
		    void *arg, struct ocre_error *error)
{
	int ret = 0;
	const struct dirent *entry;

	if (name) {
		/* This does not tell if there is another file */

		ret = ocre_is_valid_name(name) ? list_image(workdir, name, callback, arg, error) : 1;
		if (ret > 0) {
			ocre_error_set(error, OCRE_ERROR_NOT_FOUND, "Image '%s' does not exist", name);
		}

		return ret ? -1 : 0;
	}

	char *path = get_path(workdir, NULL, error);
	if (!path) {
		return -1;
	}

	DIR *d = opendir(path);
	if (!d) {
		const int saved_errno = errno;

		LOG_ERR("Failed to open directory '%s': errno=%d", path, saved_errno);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to open directory '%s': %s", path,
			       strerror(saved_errno));
		free(path);
		return -1;
	}

	free(path);

	while (!ret && (entry = readdir(d))) {
		/* The other names are for example downloads that have not finished. An image could also be removed in
		 * the meantime.
		 */

		if (ocre_is_valid_name(entry->d_name) && list_image(workdir, entry->d_name, callback, arg, error) < 0) {
			ret = -1;
		}
	}

	closedir(d);

	return ret;
}

int ocre_image_remove(const char *workdir, const char *name, struct ocre_error *error)
{
	/* This does not tell if there is another file */

	if (!ocre_is_valid_name(name)) {
		ocre_error_set(error, OCRE_ERROR_NOT_FOUND, "Image '%s' does not exist", name);
		return -1;
	}

	char *path = get_path(workdir, name, error);
	if (!path) {
		return -1;
	}

	int rc = remove(path);
	if (rc && errno == ENOENT) {
		ocre_error_set(error, OCRE_ERROR_NOT_FOUND, "Image '%s' does not exist", name);
	} else if (rc) {
		const int saved_errno = errno;

		LOG_ERR("Failed to remove image '%s': errno=%d", name, saved_errno);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to remove image '%s': %s", name,
			       strerror(saved_errno));
	}

	free(path);

	return rc ? -1 : 0;
}
