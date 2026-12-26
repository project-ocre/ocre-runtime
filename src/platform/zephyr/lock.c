/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/kernel.h>

#include <ocre/platform/lock.h>

/* Zephyr has no locks for files. But there is a single program, so nobody else can use a directory, and a list of the
 * ones that are locked is enough.
 */

struct lock {
	struct lock *next;
	int handle;
	bool shared;
	char path[];
};

static struct lock *locks;
static int last_handle;

static K_MUTEX_DEFINE(mutex);

/* Write the path without ".", ".." and repeated "/". Zephyr has no links and no current directory, so all the names of
 * a directory are the same after this, except that FAT does not distinguish capital letters. The result is not longer
 * than the path with one more "/".
 */
static void normalize(char *result, const char *path)
{
	size_t len = 0;

	while (*path) {
		const size_t part = strcspn(path, "/");

		if (part == 2 && !strncmp(path, "..", part)) {
			while (len && result[--len] != '/') {
			}
		} else if (part && !(part == 1 && *path == '.')) {
			result[len++] = '/';
			memcpy(result + len, path, part);
			len += part;
		}

		path += part;
		path += *path == '/';
	}

	result[len] = '\0';
}

int ocre_platform_lock_directory(const char *path, bool shared)
{
	struct lock *lock = malloc(sizeof(*lock) + strlen(path) + 2);
	if (!lock) {
		errno = ENOMEM;
		return -1;
	}

	normalize(lock->path, path);
	lock->shared = shared;

	k_mutex_lock(&mutex, K_FOREVER);

	for (const struct lock *other = locks; other; other = other->next) {
		if (!strcmp(other->path, lock->path) && !(shared && other->shared)) {
			k_mutex_unlock(&mutex);
			free(lock);
			errno = EBUSY;
			return -1;
		}
	}

	/* A handle is never negative */

	last_handle = last_handle == INT_MAX ? 1 : last_handle + 1;

	const int handle = last_handle;

	lock->handle = handle;
	lock->next = locks;
	locks = lock;

	k_mutex_unlock(&mutex);

	return handle;
}

void ocre_platform_unlock_directory(int handle)
{
	struct lock *found = NULL;

	k_mutex_lock(&mutex, K_FOREVER);

	for (struct lock **lock = &locks; *lock; lock = &(*lock)->next) {
		if ((*lock)->handle == handle) {
			found = *lock;
			*lock = found->next;
			break;
		}
	}

	k_mutex_unlock(&mutex);

	free(found);
}
