/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include <unistd.h>

#include "../drivers.h"
#include "../vfs_container.h"

/*
 * The files of the image of the container, which nobody can change. They are never unpacked: a file is a part of the
 * tar file of its layer. Ocre Core knows where it is, and this only reads it.
 */

#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif

struct image_mount {
	const struct ocre_vfs_image *image;
	char *src; /* What is mounted: a path in the image, without a '/' at the start */
	bool is_directory;
};

struct image_file {
	int fd;
	uint64_t offset;
	uint64_t size;
};

/* path is relative to what is mounted */
static int find(const struct image_mount *mount, const char *path, struct ocre_vfs_image_file *file)
{
	char *full = NULL;
	const size_t len = strlen(mount->src);

	if (!*path) {
		return mount->image->find(mount->image, mount->src, file);
	}

	full = malloc(len + strlen(path) + 2);
	if (!full) {
		return -ENOMEM;
	}

	memcpy(full, mount->src, len);
	full[len] = '/';
	strcpy(full + len + 1, path);

	const int rc = mount->image->find(mount->image, full, file);

	free(full);

	return rc;
}

static int image_mount(const struct ocre_vfs_options *options, void **mnt, struct ocre_error *error)
{
	struct ocre_vfs_image_file file;
	const char *src = ocre_vfs_option(options, "src");

	(void)error;

	struct image_mount *mount = calloc(1, sizeof(*mount));
	if (!mount) {
		return -ENOMEM;
	}

	mount->image = ocre_vfs_get_image(options);
	mount->src = strdup(src ? src : "");

	const int rc = mount->src ? find(mount, "", &file) : -ENOMEM;

	if (rc) {
		free(mount->src);
		free(mount);
		return rc;
	}

	mount->is_directory = file.type == OCRE_VFS_DIRECTORY;
	*mnt = mount;

	return 0;
}

static void image_unmount(void *mnt)
{
	struct image_mount *mount = mnt;

	free(mount->src);
	free(mount);
}

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static int image_open(void *mnt, const char *path, struct ocre_vfs_file *file)
{
	struct ocre_vfs_image_file found;
	const int rc = find(mnt, path, &found);

	if (rc) {
		return rc == -ENOENT && file->flags & OCRE_VFS_CREATE ? -EROFS : rc;
	}

	if (found.type == OCRE_VFS_DIRECTORY) {
		return -EISDIR;
	}

	if (file->flags & (OCRE_VFS_WRITE | OCRE_VFS_TRUNC)) {
		return -EROFS;
	}

	struct image_file *data = calloc(1, sizeof(*data));
	if (!data) {
		return -ENOMEM;
	}

	data->offset = found.offset;
	data->size = found.size;
	data->fd = open(found.layer_path, O_RDONLY | O_CLOEXEC);

	if (data->fd < 0) {
		const int open_error = errno;

		free(data);
		return -open_error;
	}

	file->data = data;

	return 0;
}

static void image_close(struct ocre_vfs_file *file)
{
	struct image_file *data = file->data;

	close(data->fd);
	free(data);
}

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static ssize_t image_read(struct ocre_vfs_file *file, void *buffer, size_t size, uint64_t offset)
{
	const struct image_file *data = file->data;

	if (offset >= data->size) {
		return 0;
	}

	if (size > data->size - offset) {
		size = (size_t)(data->size - offset);
	}

	/* When the image was loaded, the end of the file was a position that an off_t can have */

	if (lseek(data->fd, (off_t)(data->offset + offset), SEEK_SET) < 0) {
		return -errno;
	}

	const ssize_t done = read(data->fd, buffer, size);

	return done < 0 ? -errno : done;
}

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static int image_stat(void *mnt, const char *path, struct ocre_vfs_stat *st)
{
	struct ocre_vfs_image_file found;
	const int rc = find(mnt, path, &found);

	if (rc) {
		return rc;
	}

	st->type = found.type;
	st->size = found.size;

	return 0;
}

static int image_readdir(void *mnt, const char *path, unsigned int index, char *name, size_t size)
{
	struct ocre_vfs_image_file found;
	const struct image_mount *mount = mnt;
	const int rc = find(mount, path, &found);

	if (rc) {
		return rc;
	}

	return found.type == OCRE_VFS_DIRECTORY ? mount->image->list(mount->image, found.path, index, name, size)
						: -ENOTDIR;
}

static const char *const image_protocols[] = {"file", "directory", NULL};

static const char *image_protocol(void *mnt)
{
	const struct image_mount *mount = mnt;

	return mount->is_directory ? "directory,ro" : "file,ro";
}

static const char *const image_options[] = {"src", NULL};

const struct ocre_vfs_driver ocre_vfs_image_driver = {
	.name = OCRE_VFS_IMAGE_DRIVER,
	.options = image_options,
	.mount = image_mount,
	.unmount = image_unmount,
	.open = image_open,
	.close = image_close,
	.read = image_read,
	.stat = image_stat,
	.readdir = image_readdir,
	.protocols = image_protocols,
	.protocol = image_protocol,
	.flags = OCRE_VFS_READ_ONLY,
};
