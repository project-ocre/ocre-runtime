/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/platform/random.h>

#include "../drivers.h"

/*
 * Random numbers, as in /dev/random of Linux. With the option nowait, as in /dev/urandom.
 *
 * All the systems have to look the same for the container. So the driver has its own limit for each read, and only one
 * error, and it does not give what is written to the system.
 */

/* In bytes. A generator in the hardware can be slow, and nothing can interrupt it. Linux also promises only for this
 * size that a read is complete, and getentropy() has the same limit. */

#define READ_MAX   256

/* The system does not tell when it becomes ready. This only happens once, soon after it starts. In nanoseconds. */

#define READY_WAIT INT64_C(100000000)

struct random_mount {
	bool nowait;
	bool ready; /* Then it is always ready */
};

static int get_numbers(struct random_mount *mount, void *buffer, size_t size)
{
	int rc = ocre_platform_random_try(buffer, size, !mount->nowait);

	if (!rc) {
		mount->ready = true;
	}

	return rc;
}

static int random_mount(const struct ocre_vfs_options *options, void **mnt, struct ocre_error *error)
{
	const char *nowait = ocre_vfs_option(options, "nowait");
	uint8_t number;

	if (nowait && *nowait) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The only option is nowait, which has no value");
		return -EINVAL;
	}

	struct random_mount *mount = calloc(1, sizeof(*mount));
	if (!mount) {
		return -ENOMEM;
	}

	mount->nowait = nowait != NULL;

	/* If this can never work, tell it now, and not when the container already runs */

	int rc = get_numbers(mount, &number, sizeof(number));

	if (rc && rc != -EAGAIN) {
		if (rc == -ENOTSUP) {
			ocre_error_set(error, OCRE_ERROR_FAILED,
				       "This system has no random numbers that are good enough for keys. With the "
				       "option nowait, the container gets numbers that can be predicted");
		} else {
			ocre_error_set(error, OCRE_ERROR_FAILED, "The system cannot give random numbers: %s",
				       strerror(-rc));
		}

		free(mount);

		return rc;
	}

	*mnt = mount;

	return 0;
}

static int random_open(void *mnt, const char *path, struct ocre_vfs_file *file)
{
	file->data = mnt;

	return 0;
}

static ssize_t random_read(struct ocre_vfs_file *file, void *buffer, size_t size, uint64_t offset)
{
	const size_t count = size < READ_MAX ? size : READ_MAX;
	int rc = get_numbers(file->data, buffer, count);

	if (rc) {
		return rc == -EAGAIN ? rc : -EIO;
	}

	return (ssize_t)count;
}

/* The generator of the system is for everybody, and on some systems, this would set its next numbers */

static ssize_t random_write(struct ocre_vfs_file *file, const void *buffer, size_t size, uint64_t offset)
{
	return (ssize_t)size;
}

static int random_poll(struct ocre_vfs_file *file, int64_t *timeout)
{
	struct random_mount *mount = file->data;
	uint8_t number;

	if (!mount->ready && get_numbers(mount, &number, sizeof(number)) == -EAGAIN) {
		*timeout = READY_WAIT;

		return OCRE_VFS_WRITE;
	}

	return OCRE_VFS_READ | OCRE_VFS_WRITE;
}

static const char *const random_options[] = {"nowait", NULL};

const struct ocre_vfs_driver ocre_vfs_random_driver = {
	.name = "random",
	.flags = OCRE_VFS_REACHES_NOTHING,
	.options = random_options,
	.mount = random_mount,
	.unmount = free,
	.open = random_open,
	.read = random_read,
	.write = random_write,
	.poll = random_poll,
};
