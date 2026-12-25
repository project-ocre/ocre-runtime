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

#ifndef O_CLOEXEC
/* There are no other processes, for example on Zephyr */
#define O_CLOEXEC 0
#endif

static char *get_path(const char *dir, const char *name, const char *file)
{
	const size_t size = strlen(dir) + strlen(name) + strlen(file) + 3;

	char *path = malloc(size);
	if (path) {
		snprintf(path, size, "%s/%s%s%s", dir, name, *file ? "/" : "", file);
	}

	return path;
}

/* Returns when it is on the disk */
static int write_file(const char *path, const void *data, size_t len)
{
	/* The settings can have secrets in the environment variables */

	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (fd < 0) {
		return -1;
	}

	const ssize_t written = write(fd, data, len);

	int ret = written != (ssize_t)len || fsync(fd) ? -1 : 0;
	if (written >= 0 && written != (ssize_t)len) {
		errno = ENOSPC;
	}

	const int error = errno;

	close(fd);
	errno = error;

	return ret;
}

int ocre_container_store_write_config(const char *dir, const struct ocre_container_config *config)
{
	int ret = -1;
	size_t len;

	/* Replace the file at once, so there is never half of it, even if the power is lost */

	char *data = ocre_container_config_encode(config, &len);
	char *path = get_path(dir, OCRE_CONTAINER_CONFIG_FILE, "");
	char *new_path = get_path(dir, "." OCRE_CONTAINER_CONFIG_FILE, "");

	if (data && path && new_path) {
		ret = write_file(new_path, data, len) || rename(new_path, path) ? -1 : 0;
	} else {
		errno = ENOMEM;
	}

	const int error = errno;

	if (ret && new_path) {
		/* The disk can be full */

		unlink(new_path);
	}

	free(new_path);
	free(path);
	free(data);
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

/* Returns 0 if it was added, 1 if this is not a container, or -1 if there is no memory */
static int add(struct listed **list, int count, const char *containers_dir, const char *name)
{
	struct stat st;

	if (!ocre_is_valid_name(name)) {
		return 1;
	}

	char *path = get_path(containers_dir, name, OCRE_CONTAINER_CONFIG_FILE);
	if (!path) {
		return -1;
	}

	const int rc = stat(path, &st);

	free(path);

	if (rc) {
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
	const struct dirent *entry;

	*ids = NULL;

	DIR *dir = opendir(containers_dir);
	if (!dir) {
		return -1;
	}

	while (rc >= 0 && (entry = readdir(dir))) {
		rc = add(&list, count, containers_dir, entry->d_name);
		count += rc == 0;
	}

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
		errno = ENOMEM;
		return -1;
	}

	return count;
}
