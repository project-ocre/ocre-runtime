/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/platform/config.h>

#include "../drivers.h"

/*
 * The registers of a device, as a file: the offset in the file is the one from the option addr. The registers are
 * accessed one by one, in order, and each one exactly once, because reading a register can also have an effect.
 */

struct mmio_mount {
	struct mmio_mount *next;
	uintptr_t address;
	size_t size;
	size_t width; /* Of each register, in bytes */
	bool read_only;
};

/* All the ones that exist. Each register belongs to only one of them. */

static struct mmio_mount *mounts;
static pthread_mutex_t mounts_lock = PTHREAD_MUTEX_INITIALIZER;

static uintptr_t last_address(const struct mmio_mount *mount)
{
	return mount->address + mount->size - 1;
}

/* Returns false if one of the registers already belongs to somebody */
static bool take_registers(struct mmio_mount *mount, struct ocre_error *error)
{
	pthread_mutex_lock(&mounts_lock);

	const struct mmio_mount *other = mounts;
	while (other && (other->address > last_address(mount) || mount->address > last_address(other))) {
		other = other->next;
	}

	if (other) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "A container already has the registers from 0x%lx to 0x%lx",
			       (unsigned long)other->address, (unsigned long)last_address(other));
	} else {
		mount->next = mounts;
		mounts = mount;
	}

	pthread_mutex_unlock(&mounts_lock);

	return !other;
}

static int mmio_mount(const struct ocre_vfs_options *options, void **mnt, struct ocre_error *error)
{
	uint64_t address = 0;
	uint64_t size = 0;
	uint64_t width = 4;
	const char *read_only = ocre_vfs_option(options, "ro");

	if (!ocre_vfs_option(options, "addr") || !ocre_vfs_option(options, "size") || (read_only && *read_only) ||
	    ocre_vfs_option_number(options, "addr", CONFIG_OCRE_VFS_MMIO_START, CONFIG_OCRE_VFS_MMIO_END, &address,
				   error) ||
	    ocre_vfs_option_number(options, "size", 1, SIZE_MAX, &size, error) ||
	    ocre_vfs_option_number(options, "width", 1, 4, &width, error)) {
		ocre_error_set(
			error, OCRE_ERROR_FAILED,
			"The options are addr=ADDRESS, size=BYTES, width=1|2|4 and ro. The address is from 0x%lx to "
			"0x%lx",
			(unsigned long)CONFIG_OCRE_VFS_MMIO_START, (unsigned long)CONFIG_OCRE_VFS_MMIO_END);
		return -EINVAL;
	}

	if (width == 3 || address % width || size % width || size - 1 > CONFIG_OCRE_VFS_MMIO_END - address) {
		ocre_error_set(
			error, OCRE_ERROR_FAILED,
			"The address and the size have to be a multiple of the width, and inside of what is allowed");
		return -EINVAL;
	}

	struct mmio_mount *mount = malloc(sizeof(*mount));
	if (!mount) {
		return -ENOMEM;
	}

	mount->address = (uintptr_t)address;
	mount->size = (size_t)size;
	mount->width = (size_t)width;
	mount->read_only = read_only != NULL;

	if (!take_registers(mount, error)) {
		free(mount);
		return -EBUSY;
	}

	*mnt = mount;

	return 0;
}

static void mmio_unmount(void *mnt)
{
	pthread_mutex_lock(&mounts_lock);

	struct mmio_mount **position = &mounts;
	while (*position != mnt) {
		position = &(*position)->next;
	}
	*position = (*position)->next;

	pthread_mutex_unlock(&mounts_lock);

	free(mnt);
}

static int mmio_open(void *mnt, const char *path, struct ocre_vfs_file *file)
{
	struct mmio_mount *mount = mnt;

	if (*path) {
		return -ENOTDIR;
	}

	if (mount->read_only && (file->flags & OCRE_VFS_WRITE)) {
		return -EROFS;
	}

	file->data = mount;

	return 0;
}

/* Returns how many bytes to transfer, or a negative errno value */
static ssize_t check_range(const struct mmio_mount *mount, size_t size, uint64_t offset)
{
	if (offset % mount->width || size % mount->width) {
		return -EINVAL;
	}

	if (offset >= mount->size) {
		return 0;
	}

	return size < mount->size - offset ? size : mount->size - (size_t)offset;
}

static ssize_t mmio_read(struct ocre_vfs_file *file, void *buffer, size_t size, uint64_t offset)
{
	const struct mmio_mount *mount = file->data;
	ssize_t len = check_range(mount, size, offset);

	/* The buffer of the container can have any alignment */

	for (ssize_t i = 0; i < len; i += mount->width) {
		const uintptr_t address = mount->address + (size_t)offset + i;
		char *out = (char *)buffer + i;

		if (mount->width == 1) {
			*out = *(volatile uint8_t *)address;
		} else if (mount->width == 2) {
			uint16_t value = *(volatile uint16_t *)address;
			memcpy(out, &value, sizeof(value));
		} else {
			uint32_t value = *(volatile uint32_t *)address;
			memcpy(out, &value, sizeof(value));
		}
	}

	return len;
}

static ssize_t mmio_write(struct ocre_vfs_file *file, const void *buffer, size_t size, uint64_t offset)
{
	const struct mmio_mount *mount = file->data;
	ssize_t len = check_range(mount, size, offset);

	for (ssize_t i = 0; i < len; i += mount->width) {
		const uintptr_t address = mount->address + (size_t)offset + i;
		const char *in = (const char *)buffer + i;

		if (mount->width == 1) {
			*(volatile uint8_t *)address = *in;
		} else if (mount->width == 2) {
			uint16_t value;
			memcpy(&value, in, sizeof(value));
			*(volatile uint16_t *)address = value;
		} else {
			uint32_t value;
			memcpy(&value, in, sizeof(value));
			*(volatile uint32_t *)address = value;
		}
	}

	/* There is no register after the last one */

	return len || !size ? len : -ENOSPC;
}

static int mmio_stat(void *mnt, const char *path, struct ocre_vfs_stat *st)
{
	const struct mmio_mount *mount = mnt;

	if (*path) {
		return -ENOTDIR;
	}

	st->type = OCRE_VFS_REGULAR_FILE;
	st->size = mount->size;

	return 0;
}

static const char *const mmio_options[] = {"addr", "size", "width", "ro", NULL};

const struct ocre_vfs_driver ocre_vfs_mmio_driver = {
	.name = "mmio",
	.options = mmio_options,
	.mount = mmio_mount,
	.unmount = mmio_unmount,
	.open = mmio_open,
	.read = mmio_read,
	.write = mmio_write,
	.stat = mmio_stat,
};
