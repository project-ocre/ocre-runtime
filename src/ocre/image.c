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
#include "util/sha256_file.h"

#define IMAGES_DIR "/images"

LOG_MODULE_REGISTER(image, CONFIG_OCRE_LOG_LEVEL);

/* Get the path of an image, or of the directory with all of them if name is NULL */
static char *get_path(const char *workdir, const char *name)
{
	size_t size = strlen(workdir) + strlen(IMAGES_DIR "/") + (name ? strlen(name) : 0) + 1;

	char *path = malloc(size);
	if (!path) {
		LOG_ERR("Failed to allocate memory for image path");
		return NULL;
	}

	snprintf(path, size, "%s" IMAGES_DIR "%s%s", workdir, name ? "/" : "", name ? name : "");

	return path;
}

/* Returns 1 if this is not an image */
static int list_image(const char *workdir, const char *name,
		      void (*callback)(void *arg, const struct ocre_image *image), void *arg)
{
	struct stat st;
	char sha256[OCRE_SHA256_SIZE] = "";

	char *path = get_path(workdir, name);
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
		    void *arg)
{
	int ret = 0;
	const struct dirent *entry;

	if (name) {
		return ocre_is_valid_name(name) && !list_image(workdir, name, callback, arg) ? 0 : -1;
	}

	char *path = get_path(workdir, NULL);
	if (!path) {
		return -1;
	}

	DIR *d = opendir(path);
	if (!d) {
		LOG_ERR("Failed to open directory '%s': errno=%d", path, errno);
		free(path);
		return -1;
	}

	free(path);

	while (!ret && (entry = readdir(d))) {
		/* The other names are for example downloads that have not finished. An image could also be removed in
		 * the meantime.
		 */

		if (ocre_is_valid_name(entry->d_name) && list_image(workdir, entry->d_name, callback, arg) < 0) {
			ret = -1;
		}
	}

	closedir(d);

	return ret;
}

int ocre_image_remove(const char *workdir, const char *name)
{
	if (!ocre_is_valid_name(name)) {
		LOG_ERR("Invalid image name");
		return -1;
	}

	char *path = get_path(workdir, name);
	if (!path) {
		return -1;
	}

	int rc = remove(path);
	if (rc) {
		LOG_ERR("Failed to remove image '%s': errno=%d", name, errno);
	}

	free(path);

	return rc ? -1 : 0;
}
