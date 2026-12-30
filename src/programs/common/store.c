/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ocre/common.h>

#include "../../ocre/container_directory.h"
#include "../../ocre/container_image.h"
#include "../../ocre/ocre.h"

#include "store.h"

#define STATUS_FILE  "status"
#define RESTART_FILE "restart"

/* After the exit status */
#define STOPPED	     " stopped"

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

	if (!ocre_is_valid_name(id)) {
		errno = ENOENT;
		return -1;
	}

	char *path = ocre_store_path(containers_dir, id);
	if (!path) {
		errno = ENOMEM;
		return -1;
	}

	entry->dir = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (entry->dir >= 0) {
		entry->config = openat(entry->dir, OCRE_CONTAINER_CONFIG_FILE, O_RDONLY | O_CLOEXEC);
	}

	const int saved_errno = errno;

	free(path);

	if (entry->config < 0) {
		ocre_store_close(entry);
		errno = saved_errno == ENOTDIR ? ENOENT : saved_errno;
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

int ocre_store_lock(const struct store_entry *entry, bool exclusive)
{
	struct stat st;

	if (flock(entry->config, (exclusive ? LOCK_EX : LOCK_SH) | LOCK_NB)) {
		return -1;
	}

	/* It could have been removed just before we got the lock */

	return fstat(entry->config, &st) || !st.st_nlink ? -1 : 0;
}

/* Replace a file at once, so there is never half of it, even if the power is lost */
static int replace_file(int dir, const char *name, const void *data, size_t len)
{
	char new_name[16];

	snprintf(new_name, sizeof(new_name), ".%s", name);

	int fd = openat(dir, new_name, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);

	int rc = fd < 0 || write(fd, data, len) != (ssize_t)len || fsync(fd) || renameat(dir, new_name, dir, name);
	if (rc) {
		fprintf(stderr, "Failed to write file '%s' of the container: %s\n", name, strerror(errno));
		unlinkat(dir, new_name, 0);
	}

	if (fd >= 0) {
		close(fd);
	}

	return rc ? -1 : 0;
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

	if (!ret && ocre_container_image_check(config)) {
		errno = EINVAL;
		ret = -1;
	}

	if (ret) {
		fprintf(stderr, "Failed to read the configuration of the container: %s\n", strerror(errno));
	}

	free(data);

	return ret;
}

int ocre_store_write_status(const struct store_entry *entry, const struct store_status *status)
{
	char buffer[32];

	const int len = snprintf(buffer, sizeof(buffer), "%d%s\n", status->exit_status, status->stopped ? STOPPED : "");

	if (!replace_file(entry->dir, STATUS_FILE, buffer, len)) {
		return 0;
	}

	/* The container can have filled the disk. But since its start there is a file, which already has its space. */

	const int fd = openat(entry->dir, STATUS_FILE, O_WRONLY | O_CLOEXEC);
	const bool written = fd >= 0 && pwrite(fd, buffer, len, 0) == len && !ftruncate(fd, len) && !fsync(fd);

	if (fd >= 0) {
		close(fd);
	}

	return written ? 0 : -1;
}

int ocre_store_read_status(const struct store_entry *entry, struct store_status *status)
{
	char buffer[32] = {0};

	int fd = openat(entry->dir, STATUS_FILE, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		return -1;
	}

	ssize_t len = read(fd, buffer, sizeof(buffer) - 1);

	close(fd);

	status->stopped = strstr(buffer, STOPPED);

	return len > 0 && sscanf(buffer, "%d", &status->exit_status) == 1 ? 0 : -1;
}

void ocre_store_clear_status(const struct store_entry *entry)
{
	unlinkat(entry->dir, STATUS_FILE, 0);
}

void ocre_store_set_restart(const struct store_entry *entry, bool restart)
{
	int rc = restart ? replace_file(entry->dir, RESTART_FILE, "", 0) : unlinkat(entry->dir, RESTART_FILE, 0);

	/* The user is told that the container was started or killed after this. So it must not be forgotten if the
	 * power is lost, because this decides if the container starts at boot.
	 */

	if (!rc && fsync(entry->dir)) {
		fprintf(stderr, "Failed to write the directory of the container: %s\n", strerror(errno));
	}
}

bool ocre_store_get_restart(const struct store_entry *entry)
{
	return !faccessat(entry->dir, RESTART_FILE, F_OK, 0);
}

int ocre_store_remove(const char *containers_dir, const char *id, struct ocre_error *error)
{
	char *path = ocre_store_path(containers_dir, id);
	if (!path) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return -1;
	}

	const int rc = ocre_container_directory_remove(path);
	if (rc > 0) {
		fprintf(stderr, "Failed to remove all the files that were in '%s'\n", path);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Container '%s' was removed, but not all of its files", id);
	} else if (rc) {
		fprintf(stderr, "Failed to remove '%s'\n", path);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to remove the files of container '%s'", id);
	}

	free(path);

	return rc;
}
