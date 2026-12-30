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
#include <ocre/platform/path.h>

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

int ocre_platform_lock_directory(const char *path, bool shared)
{
	char *real = ocre_platform_real_path(path);
	struct lock *lock = real ? malloc(sizeof(*lock) + strlen(real) + 1) : NULL;

	if (!lock) {
		free(real);
		errno = ENOMEM;
		return -1;
	}

	strcpy(lock->path, real);
	free(real);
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
