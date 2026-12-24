/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ocre/common.h>

#include "../../ocre/ocre.h"
#include "../../ocre/util/container_directory.h"

#include "store.h"

#define STATUS_FILE	"status"
#define SUPERVISOR_FILE "restart"

char *ocre_store_path(const char *dir, const char *name)
{
	char *path;

	if (asprintf(&path, "%s/%s", dir, name) < 0) {
		fprintf(stderr, "Failed to allocate memory for path\n");
		return NULL;
	}

	return path;
}

int ocre_store_open(const char *containers_dir, const char *id, struct store_entry *entry)
{
	*entry = (struct store_entry){.dir = -1, .config = -1};

	char *path = ocre_is_valid_name(id) ? ocre_store_path(containers_dir, id) : NULL;
	if (path) {
		entry->dir = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		free(path);
	}

	if (entry->dir >= 0) {
		entry->config = openat(entry->dir, OCRE_CONTAINER_CONFIG_FILE, O_RDONLY | O_CLOEXEC);
	}

	if (entry->config < 0) {
		ocre_store_close(entry);
		return -1;
	}

	return 0;
}

void ocre_store_close(struct store_entry *entry)
{
	if (entry->config >= 0) {
		close(entry->config);
	}

	if (entry->dir >= 0) {
		close(entry->dir);
	}

	*entry = (struct store_entry){.dir = -1, .config = -1};
}

/* It could have been removed just before we got the lock */
static int check_locked(const struct store_entry *entry)
{
	struct stat st;

	return fstat(entry->config, &st) || !st.st_nlink ? -1 : 0;
}

int ocre_store_lock(const struct store_entry *entry, bool exclusive)
{
	return flock(entry->config, (exclusive ? LOCK_EX : LOCK_SH) | LOCK_NB) ? -1 : check_locked(entry);
}

int ocre_store_wait(const struct store_entry *entry)
{
	while (flock(entry->config, LOCK_SH)) {
		if (errno != EINTR) {
			return -1;
		}
	}

	return check_locked(entry);
}

/* Replace a file at once, so there is never half of it, even if the power is lost */
static int replace_file(int dir, const char *name, const void *data, size_t len)
{
	char new_name[16];

	snprintf(new_name, sizeof(new_name), ".%s", name);

	/* The configuration can have secrets in the environment variables */

	int fd = openat(dir, new_name, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);

	/* The containers are listed by the time of the configuration. The one set by the kernel can be the same for
	 * files that were created one after the other.
	 */

	struct timespec times[2];
	clock_gettime(CLOCK_REALTIME, &times[0]);
	times[1] = times[0];

	int rc = fd < 0 || write(fd, data, len) != (ssize_t)len || futimens(fd, times) || fsync(fd) ||
		 renameat(dir, new_name, dir, name);
	if (rc) {
		fprintf(stderr, "Failed to write file '%s' of the container: %s\n", name, strerror(errno));
	}

	if (fd >= 0) {
		close(fd);
	}

	return rc ? -1 : 0;
}

int ocre_store_write_config(const char *dir, const struct ocre_container_config *config)
{
	int ret = -1;
	size_t len;

	char *data = ocre_container_config_encode(config, &len);
	if (!data) {
		fprintf(stderr, "Failed to allocate memory for the configuration of the container\n");
		return -1;
	}

	int fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (fd >= 0) {
		ret = replace_file(fd, OCRE_CONTAINER_CONFIG_FILE, data, len);
		close(fd);
	}

	free(data);

	return ret;
}

int ocre_store_read_config(const struct store_entry *entry, struct ocre_container_config *config)
{
	int ret = -1;
	struct stat st;

	memset(config, 0, sizeof(*config));

	char *data = fstat(entry->config, &st) ? NULL : malloc(st.st_size + 1);

	if (data && pread(entry->config, data, st.st_size, 0) == st.st_size) {
		ret = ocre_container_config_decode(data, st.st_size, config);
	}

	if (!ret && !config->image) {
		errno = EINVAL;
		ret = -1;
	}

	if (ret) {
		fprintf(stderr, "Failed to read the configuration of the container: %s\n", strerror(errno));
	}

	free(data);

	return ret;
}

int ocre_store_write_status(const struct store_entry *entry, int exit_status)
{
	char buffer[16];

	return replace_file(entry->dir, STATUS_FILE, buffer, snprintf(buffer, sizeof(buffer), "%d\n", exit_status));
}

int ocre_store_read_status(const struct store_entry *entry, int *exit_status)
{
	char buffer[16] = {0};

	int fd = openat(entry->dir, STATUS_FILE, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		return -1;
	}

	ssize_t len = read(fd, buffer, sizeof(buffer) - 1);

	close(fd);

	return len > 0 && sscanf(buffer, "%d", exit_status) == 1 ? 0 : -1;
}

void ocre_store_clear_status(const struct store_entry *entry)
{
	unlinkat(entry->dir, STATUS_FILE, 0);
}

int ocre_store_set_supervisor(const struct store_entry *entry, const char *name)
{
	return replace_file(entry->dir, SUPERVISOR_FILE, name, strlen(name));
}

bool ocre_store_is_supervisor(const struct store_entry *entry, const char *name)
{
	char buffer[64] = {0};

	int fd = openat(entry->dir, SUPERVISOR_FILE, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		return false;
	}

	ssize_t len = read(fd, buffer, sizeof(buffer) - 1);

	close(fd);

	return len >= 0 && !strcmp(buffer, name);
}

int ocre_store_clear_supervisor(const struct store_entry *entry)
{
	return unlinkat(entry->dir, SUPERVISOR_FILE, 0);
}

int ocre_store_remove(const char *containers_dir, const char *id)
{
	char *path = ocre_store_path(containers_dir, id);
	if (!path) {
		return -1;
	}

	int rc = ocre_util_remove_container_directory(path);
	if (rc) {
		fprintf(stderr, "Failed to remove '%s'\n", path);
	}

	free(path);

	return rc;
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

	return (x->created.tv_nsec > y->created.tv_nsec) - (x->created.tv_nsec < y->created.tv_nsec);
}

int ocre_store_list(const char *containers_dir, char ***ids)
{
	int count = 0;
	struct stat st;
	const struct dirent *entry;
	struct listed *list = NULL;
	char config[NAME_MAX + sizeof("/" OCRE_CONTAINER_CONFIG_FILE)];

	*ids = NULL;

	DIR *dir = opendir(containers_dir);
	if (!dir) {
		fprintf(stderr, "Failed to open '%s': %s\n", containers_dir, strerror(errno));
		return -1;
	}

	while ((entry = readdir(dir))) {
		snprintf(config, sizeof(config), "%s/" OCRE_CONTAINER_CONFIG_FILE, entry->d_name);

		if (!ocre_is_valid_name(entry->d_name) || fstatat(dirfd(dir), config, &st, 0)) {
			continue;
		}

		struct listed *new_list = realloc(list, (count + 1) * sizeof(*list));
		char *id = strdup(entry->d_name);
		if (!new_list || !id) {
			list = new_list ? new_list : list;
			free(id);
			goto error;
		}

		list = new_list;
		list[count++] = (struct listed){.id = id, .created = st.st_mtim};
	}

	*ids = calloc(count + 1, sizeof(char *));
	if (!*ids) {
		goto error;
	}

	if (count) {
		qsort(list, count, sizeof(*list), compare);
	}

	for (int i = 0; i < count; i++) {
		(*ids)[i] = list[i].id;
	}

	free(list);
	closedir(dir);

	return count;

error:
	fprintf(stderr, "Failed to allocate memory for the list of containers\n");

	while (count) {
		free(list[--count].id);
	}

	free(list);
	closedir(dir);

	return -1;
}
