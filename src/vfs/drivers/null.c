/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "../drivers.h"

/* Nothing to read, and what is written is discarded */

static ssize_t null_read(struct ocre_vfs_file *file, void *buffer, size_t size, uint64_t offset)
{
	return 0;
}

static ssize_t null_write(struct ocre_vfs_file *file, const void *buffer, size_t size, uint64_t offset)
{
	return (ssize_t)size;
}

const struct ocre_vfs_driver ocre_vfs_null_driver = {
	.name = "null",
	.flags = OCRE_VFS_REACHES_NOTHING,
	.read = null_read,
	.write = null_write,
};
