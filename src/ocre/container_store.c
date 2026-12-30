/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <ocre/common.h>

#include "container_store.h"
#include "ocre.h"
#include "util/directory.h"
#include "util/file.h"

#ifndef O_CLOEXEC
/* There are no other processes, for example on Zephyr */
#define O_CLOEXEC 0
#endif

#define RESTART_FILE "restart"

static char *get_path(const char *dir, const char *name, const char *file)
{
	return ocre_util_path("%s/%s%s%s", dir, name, *file ? "/" : "", file);
}

int ocre_container_store_write_config(const char *dir, const struct ocre_container_config *config)
{
	size_t len;

	char *data = ocre_container_config_encode(config, &len);
	if (!data) {
		errno = ENOMEM;
		return -1;
	}

	const int ret = ocre_util_replace_file(dir, OCRE_CONTAINER_CONFIG_FILE, data, len);
	const int error = errno;

	free(data);
	errno = error;

	return ret;
}

int ocre_container_store_read_config(const char *dir, struct ocre_container_config *config)
{
	int ret = -1;
	size_t len;

	memset(config, 0, sizeof(*config));

	char *path = get_path(dir, OCRE_CONTAINER_CONFIG_FILE, "");
	if (!path) {
		errno = ENOMEM;
		return -1;
	}

	char *data = ocre_util_read_file(path, &len);
	if (data) {
		ret = ocre_container_config_decode(data, len, config);
	}

	if (!ret && !config->image) {
		errno = EINVAL;
		ret = -1;
	}

	const int error = errno;

	free(data);
	free(path);
	errno = error;

	return ret;
}

int ocre_container_store_set_restart(const char *dir, bool restart)
{
	int ret;

	char *path = get_path(dir, RESTART_FILE, "");
	if (!path) {
		errno = ENOMEM;
		return -1;
	}

	/* The file is empty. It exists or not, so it does not need another name while it is written. */

	if (restart) {
		int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);

		ret = fd < 0 || close(fd) ? -1 : 0;
	} else {
		ret = unlink(path) && errno != ENOENT ? -1 : 0;
	}

	const int error = errno;

	if (!ret) {
		ocre_util_sync_directory(dir);
	}

	free(path);
	errno = error;

	return ret;
}

int ocre_container_store_get_restart(const char *dir)
{
	int ret = 1;
	struct stat st;

	char *path = get_path(dir, RESTART_FILE, "");
	if (!path) {
		errno = ENOMEM;
		return -1;
	}

	if (stat(path, &st)) {
		ret = errno == ENOENT ? 0 : -1;
	}

	const int error = errno;

	free(path);
	errno = error;

	return ret;
}

struct listed {
	char *id;
	struct timespec created;
};

static int compare(const void *a, const void *b)
{
	const struct listed *x = a, *y = b;

	if (x->created.tv_sec != y->created.tv_sec) {
		return x->created.tv_sec < y->created.tv_sec ? -1 : 1;
	}

	if (x->created.tv_nsec != y->created.tv_nsec) {
		return x->created.tv_nsec < y->created.tv_nsec ? -1 : 1;
	}

	return strcmp(x->id, y->id);
}

/* Returns 0 if it was added, 1 if this is not a container, or -1 if there is no memory. A container that cannot be
 * read, for example because it belongs to another user, is still one. Then the time is not known.
 */
static int add(struct listed **list, int count, const char *containers_dir, const char *name)
{
	struct stat st = {0};

	if (!ocre_is_valid_name(name)) {
		return 1;
	}

	char *path = get_path(containers_dir, name, OCRE_CONTAINER_CONFIG_FILE);
	if (!path) {
		return -1;
	}

	const bool missing = stat(path, &st) && (errno == ENOENT || errno == ENOTDIR);

	free(path);

	if (missing) {
		return 1;
	}

	struct listed *new_list = realloc(*list, (count + 1) * sizeof(**list));
	if (!new_list) {
		return -1;
	}

	*list = new_list;

	char *id = strdup(name);
	if (!id) {
		return -1;
	}

	new_list[count] = (struct listed){.id = id, .created = st.st_mtim};

	return 0;
}

int ocre_container_store_list(const char *containers_dir, char ***ids)
{
	int rc = 0;
	int count = 0;
	struct listed *list = NULL;

	*ids = NULL;

	DIR *dir = opendir(containers_dir);
	if (!dir) {
		return -1;
	}

	while (rc >= 0) {
		errno = 0;

		const struct dirent *entry = readdir(dir);

		if (!entry) {
			/* If a part of them is missing, somebody could remove what these use */

			rc = errno ? -1 : 0;
			break;
		}

		rc = add(&list, count, containers_dir, entry->d_name);
		count += rc == 0;
	}

	const int saved_errno = errno;

	closedir(dir);

	if (rc >= 0) {
		*ids = calloc(count + 1, sizeof(char *));
	}

	if (*ids && count) {
		qsort(list, count, sizeof(*list), compare);
	}

	for (int i = 0; i < count; i++) {
		if (*ids) {
			(*ids)[i] = list[i].id;
		} else {
			free(list[i].id);
		}
	}

	free(list);

	if (!*ids) {
		errno = rc < 0 && saved_errno ? saved_errno : ENOMEM;
		return -1;
	}

	return count;
}
