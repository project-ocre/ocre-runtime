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
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sys/file.h>
#include <sys/stat.h>

#include <ocre/platform/config.h>
#include <ocre/platform/log.h>
#include <ocre/platform/random.h>

#include "../../../vfs/drivers/bus.h"
#include "bus_directory.h"

LOG_MODULE_REGISTER(vfs_bus_directory, CONFIG_OCRE_LOG_LEVEL);

/* Between the name and the role. It cannot be in a name. */

#define SEPARATOR  ','

#define OPEN_FLAGS (O_RDWR | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW)

/* Only fails to join if others remove the new file each time */

#define MAX_TRIES  100

/* Also the ones next to it. The file is the last one, so if this process ends in between, others still find it. */

static void remove_leftover(int dir, const char *file)
{
	const char *id = strchr(file, SEPARATOR) + 2;
	char name[1 + OCRE_VFS_BUS_ID_LEN + sizeof(OCRE_VFS_BUS_BACK)];

	snprintf(name, sizeof(name), ".%s", id);
	unlinkat(dir, name, 0);
	snprintf(name, sizeof(name), ".%s" OCRE_VFS_BUS_BACK, id);
	unlinkat(dir, name, 0);
	unlinkat(dir, file, 0);
}

int ocre_vfs_bus_for_each(const char *directory,
			  int (*function)(void *arg, const char *name, char role, const char *id, int fd),
			  bool (*filter)(void *arg, const char *name, char role), void *arg)
{
	int rc = 0;
	int error = 0;
	const struct dirent *entry;
	DIR *dir = opendir(directory);

	if (!dir) {
		/* It only exists after somebody joined */

		return errno == ENOENT ? 0 : -errno;
	}

	while (!rc && (entry = readdir(dir))) {
		char name[OCRE_VFS_BUS_NAME_MAX + 1];
		const char *separator = strchr(entry->d_name, SEPARATOR);
		size_t len = separator ? (size_t)(separator - entry->d_name) : 0;

		if (!separator || len >= sizeof(name) || strlen(separator) != 2 + OCRE_VFS_BUS_ID_LEN) {
			continue;
		}

		memcpy(name, entry->d_name, len);
		name[len] = '\0';

		const char role = separator[1];

		if (filter && !filter(arg, name, role)) {
			continue;
		}

		int fd = openat(dirfd(dir), entry->d_name, OPEN_FLAGS);
		if (fd < 0) {
			/* It can leave at any time */

			error = errno == ENOENT ? error : -errno;
			continue;
		}

		if (!flock(fd, LOCK_SH | LOCK_NB)) {
			/* Its process ended without leaving */

			remove_leftover(dirfd(dir), entry->d_name);
		} else if (errno == EWOULDBLOCK) {
			rc = function ? function(arg, name, role, separator + 2, fd) : 0;
		}

		close(fd);
	}

	closedir(dir);

	return rc ? rc : error;
}

static int create_directory(const char *path)
{
	return mkdir(path, 0700) && errno != EEXIST ? -errno : 0;
}

/* Also the one with all the buses */

static int create_directories(const char *directory)
{
	char *parent = strdup(directory);

	if (!parent) {
		return -ENOMEM;
	}

	*strrchr(parent, '/') = '\0';

	int rc = create_directory(parent);

	free(parent);

	return rc ? rc : create_directory(directory);
}

/* Returns -EAGAIN if somebody else removed the file */

static int create_locked(const char *path)
{
	struct stat st;

	if (mkfifo(path, 0600)) {
		return errno == EEXIST ? -EAGAIN : -errno;
	}

	int rc = 0;
	int fd = open(path, OPEN_FLAGS);

	/* Until it is locked, others think that it belongs to nobody. If they already have it open, it cannot be
	 * locked, and otherwise the lock comes after they removed it.
	 */

	if (fd < 0) {
		rc = errno == ENOENT ? -EAGAIN : -errno;
	} else if (flock(fd, LOCK_EX | LOCK_NB)) {
		rc = errno == EWOULDBLOCK ? -EAGAIN : -errno;
	} else if (fstat(fd, &st)) {
		rc = -errno;
	} else if (!st.st_nlink) {
		rc = -EAGAIN;
	}

	if (!rc) {
		return fd;
	}

	unlink(path);

	if (fd >= 0) {
		close(fd);
	}

	return rc;
}

int ocre_vfs_bus_join(const char *directory, const char *name, char role, char **path)
{
	const size_t size = strlen(directory) + 1 + strlen(name) + 2 + OCRE_VFS_BUS_ID_LEN + 1;
	int rc = create_directories(directory);

	if (rc) {
		LOG_ERR("Failed to create '%s': %d", directory, rc);
		return rc;
	}

	/* Remove what others left. This is only to not leave it there forever, so it does not matter if it fails. */

	ocre_vfs_bus_for_each(directory, NULL, NULL, NULL);

	*path = malloc(size);
	if (!*path) {
		return -ENOMEM;
	}

	rc = -EAGAIN;

	for (int i = 0; i < MAX_TRIES && rc == -EAGAIN; i++) {
		uint64_t id;

		if (ocre_platform_random(&id, sizeof(id))) {
			rc = -EIO;
			break;
		}

		snprintf(*path, size, "%s/%s%c%c%016" PRIx64, directory, name, SEPARATOR, role, id);
		rc = create_locked(*path);
	}

	if (rc < 0) {
		LOG_ERR("Failed to create a pipe in '%s': %d", directory, rc);
		free(*path);

		/* Never tell the container to wait for this */

		return rc == -EAGAIN ? -EBUSY : rc;
	}

	return rc;
}

void ocre_vfs_bus_leave(int fd, char *path)
{
	unlink(path);
	close(fd);
	free(path);
}
