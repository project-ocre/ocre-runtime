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

#ifdef CONFIG_OCRE_VFS_MMIO_MAP
#include <ocre/platform/mmio.h>

/* The system decides who can use which addresses. The last one is the largest offset in a file. */

#define CONFIG_OCRE_VFS_MMIO_START 0
#define CONFIG_OCRE_VFS_MMIO_END   (UINTPTR_MAX > INT64_MAX ? INT64_MAX : UINTPTR_MAX)
#endif

#include "../drivers.h"

/*
 * The registers of a device, as a file: the offset in the file is the one from the option addr. The registers are
 * accessed one by one, in order, and each one exactly once, because reading a register can also have an effect.
 */

struct mmio_mount {
	struct mmio_mount *next;
	uintptr_t address;
	uintptr_t registers; /* Where they are mapped, or the same as the address */
	size_t size;
	size_t width; /* Of each register, in bytes */
	bool read_only;
#ifdef CONFIG_OCRE_VFS_MMIO_MAP
	struct ocre_platform_mmio *mapping;
#endif
};

/* All the ones that exist. Each register belongs to only one of them. */

static struct mmio_mount *mounts;
static unsigned int program;
static pthread_mutex_t mounts_lock = PTHREAD_MUTEX_INITIALIZER;

static uintptr_t last_address(const struct mmio_mount *mount)
{
	return mount->address + mount->size - 1;
}

static bool overlaps(const struct mmio_mount *one, const struct mmio_mount *other)
{
	return one->address <= last_address(other) && other->address <= last_address(one);
}

static void set_owner(const struct mmio_mount *owner, struct ocre_error *error)
{
	ocre_error_set(error, OCRE_ERROR_FAILED, "A container already has the registers from 0x%lx to 0x%lx",
		       (unsigned long)owner->address, (unsigned long)last_address(owner));
}

/* Returns false if one of the registers already belongs to somebody */
static bool take_registers(struct mmio_mount *mount, struct ocre_error *error)
{
	pthread_mutex_lock(&mounts_lock);

	if (ocre_vfs_is_other_program(&program)) {
		mounts = NULL;
	}

	const struct mmio_mount *other = mounts;
	while (other && !overlaps(mount, other)) {
		other = other->next;
	}

	if (other) {
		set_owner(other, error);
	} else {
		mount->next = mounts;
		mounts = mount;
	}

	pthread_mutex_unlock(&mounts_lock);

	return !other;
}

static void release_registers(struct mmio_mount *mount)
{
	pthread_mutex_lock(&mounts_lock);

	struct mmio_mount **position = &mounts;
	while (*position != mount) {
		position = &(*position)->next;
	}
	*position = mount->next;

	pthread_mutex_unlock(&mounts_lock);
}

static int parse(const struct ocre_vfs_options *options, struct mmio_mount *mount, struct ocre_error *error)
{
	uint64_t address = 0;
	uint64_t size = 0;
	uint64_t width = 4;
	const char *read_only = ocre_vfs_option(options, "ro");

	/* Both limits are inside, so without this, the address 0 would be allowed */

	if (!CONFIG_OCRE_VFS_MMIO_END) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "This firmware does not allow any address. Set CONFIG_OCRE_VFS_MMIO_START and "
			       "CONFIG_OCRE_VFS_MMIO_END in its configuration");
		return -EINVAL;
	}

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

	mount->address = (uintptr_t)address;
	mount->registers = mount->address;
	mount->size = (size_t)size;
	mount->width = (size_t)width;
	mount->read_only = read_only != NULL;

	return 0;
}

static int mmio_mount(const struct ocre_vfs_options *options, void **mnt, struct ocre_error *error)
{
	struct mmio_mount *mount = calloc(1, sizeof(*mount));

	if (!mount) {
		return -ENOMEM;
	}

	int rc = parse(options, mount, error);
	if (!rc && !take_registers(mount, error)) {
		rc = -EBUSY;
	}

	if (rc) {
		free(mount);
		return rc;
	}

#ifdef CONFIG_OCRE_VFS_MMIO_MAP
	rc = ocre_platform_mmio_open(mount->address, mount->size, mount->read_only, &mount->mapping, &mount->registers,
				     error);
	if (rc) {
		release_registers(mount);
		free(mount);
		return rc;
	}
#endif

	*mnt = mount;

	return 0;
}

static void mmio_unmount(void *mnt)
{
	struct mmio_mount *mount = mnt;

#ifdef CONFIG_OCRE_VFS_MMIO_MAP
	ocre_platform_mmio_close(mount->mapping);
#endif

	release_registers(mount);
	free(mount);
}

#ifdef CONFIG_OCRE_VFS_CONFLICT
static int mmio_conflict(const struct ocre_vfs_options *options, const struct ocre_vfs_options *other,
			 struct ocre_error *error)
{
	struct mmio_mount mount, owner;

	if (parse(options, &mount, NULL) || parse(other, &owner, NULL) || !overlaps(&mount, &owner)) {
		return 0;
	}

	set_owner(&owner, error);

	return -EBUSY;
}
#endif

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
		const uintptr_t address = mount->registers + (size_t)offset + i;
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
		const uintptr_t address = mount->registers + (size_t)offset + i;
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

static const char *const mmio_protocols[] = {"registers", NULL};

static const char *mmio_protocol(void *mnt)
{
	const struct mmio_mount *mount = mnt;

	if (mount->width == 1) {
		return mount->read_only ? "registers,width=1,ro" : "registers,width=1";
	}

	if (mount->width == 2) {
		return mount->read_only ? "registers,width=2,ro" : "registers,width=2";
	}

	return mount->read_only ? "registers,width=4,ro" : "registers,width=4";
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
	.protocols = mmio_protocols,
	.protocol = mmio_protocol,
#ifdef CONFIG_OCRE_VFS_CONFLICT
	.conflict = mmio_conflict,
#endif
};
