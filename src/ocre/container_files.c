/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ocre/error.h>
#include <ocre/platform/config.h>
#include <ocre/platform/log.h>

#include "container_files.h"
#include "oci/files.h"
#include "oci/info.h"
#include "util/directory.h"
#include "util/file.h"
#include "util/string_array.h"

#ifdef CONFIG_OCRE_VFS
#include "../vfs/vfs_container.h"
#endif

LOG_MODULE_REGISTER(container_files, CONFIG_OCRE_LOG_LEVEL);

#ifndef O_CLOEXEC
/* There are no other processes, for example on Zephyr */
#define O_CLOEXEC 0
#endif

#define COPY_SIZE 4096

struct ocre_image_files {
#ifdef CONFIG_OCRE_VFS
	struct ocre_vfs_image image; /* Has to be the first */
#endif
	struct ocre_oci_files table;
	char **layers; /* The paths of the tar files */
};

#ifdef CONFIG_OCRE_VFS

/* For the driver */

static int find(const struct ocre_vfs_image *image, const char *path, struct ocre_vfs_image_file *file)
{
	const struct ocre_image_files *files = (const struct ocre_image_files *)image;
	const struct ocre_oci_file *found = ocre_oci_files_find(&files->table, path);

	if (!found) {
		return -errno;
	}

	*file = (struct ocre_vfs_image_file){
		.path = found->path,
		.type = found->type == OCRE_OCI_DIRECTORY ? OCRE_VFS_DIRECTORY : OCRE_VFS_REGULAR_FILE,
		.layer_path = files->layers[found->layer],
		.offset = found->offset,
		.size = found->size,
	};

	return 0;
}

static int list(const struct ocre_vfs_image *image, const char *path, unsigned int index, char *name, size_t size)
{
	const struct ocre_image_files *files = (const struct ocre_image_files *)image;
	const char *found = ocre_oci_files_get_child(&files->table, path, index);

	if (!found) {
		return -ENOENT;
	}

	if (strlen(found) >= size) {
		return -ENAMETOOLONG;
	}

	strcpy(name, found);

	return 0;
}

const struct ocre_vfs_image *ocre_container_files_get_image(const struct ocre_image_files *files)
{
	return files ? &files->image : NULL;
}

#endif /* CONFIG_OCRE_VFS */

struct ocre_image_files *ocre_container_files_open(const char *images_dir, const struct ocre_oci_info *info,
						   struct ocre_error *error)
{
	struct ocre_image_files *files = calloc(1, sizeof(*files));

	if (!files) {
		goto no_memory;
	}

#ifdef CONFIG_OCRE_VFS
	files->image = (struct ocre_vfs_image){.find = find, .list = list};
#endif

	files->layers = calloc(ocre_util_string_array_size((const char **)info->layers) + 1, sizeof(char *));

	if (!files->layers) {
		goto no_memory;
	}

	for (size_t i = 0; info->layers && info->layers[i]; i++) {
		files->layers[i] = ocre_util_path("%s/layers/%s", images_dir, info->layers[i]);
		if (!files->layers[i]) {
			goto no_memory;
		}

		if (ocre_oci_files_read(&files->table, files->layers[i], (unsigned int)i, error)) {
			goto failed;
		}
	}

	if (ocre_oci_files_complete(&files->table, error)) {
		goto failed;
	}

	return files;

no_memory:
	ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");

failed:
	ocre_container_files_close(files);

	return NULL;
}

void ocre_container_files_close(struct ocre_image_files *files)
{
	if (files) {
		ocre_oci_files_free(&files->table);
		ocre_util_string_array_free(files->layers);
		free(files);
	}
}

const struct ocre_oci_files *ocre_container_files_get_table(const struct ocre_image_files *files)
{
	return files ? &files->table : NULL;
}

/* The copy. The directories that are not done yet are in a list, because a small device has no room for a recursion. */

struct item {
	const char *path; /* In the image */
	char *target;
	struct item *next;
};

struct copy {
	const struct ocre_image_files *files;
	struct item *directories;
	unsigned int count; /* Links can lead to the same directory many times, also in a circle */
	char *buffer;
};

static int write_all(int fd, const char *data, size_t size)
{
	while (size) {
		const ssize_t written = write(fd, data, size);

		if (written <= 0) {
			errno = written ? errno : ENOSPC;
			return -1;
		}

		data += written;
		size -= (size_t)written;
	}

	return 0;
}

static int copy_content(int source, int fd, uint64_t size, char *buffer)
{
	while (size) {
		const ssize_t count = read(source, buffer, size < COPY_SIZE ? (size_t)size : COPY_SIZE);

		if (count <= 0) {
			/* The file is shorter than when the image was loaded */

			errno = count ? errno : EIO;
			return -1;
		}

		if (write_all(fd, buffer, (size_t)count)) {
			return -1;
		}

		size -= (uint64_t)count;
	}

	return fsync(fd);
}

static int copy_file(const struct copy *copy, const struct ocre_oci_file *file, const char *target)
{
	int fd = -1;
	int ret = -1;
	const int source = open(copy->files->layers[file->layer], O_RDONLY | O_CLOEXEC);

	if (source >= 0 && lseek(source, (off_t)file->offset, SEEK_SET) >= 0) {
		fd = open(target, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
	}

	if (fd >= 0) {
		ret = copy_content(source, fd, file->size, copy->buffer);
	}

	const int saved_errno = errno;

	/* Some file systems only write now */

	if (fd >= 0 && close(fd) && !ret) {
		ret = -1;
	} else {
		errno = saved_errno;
	}

	if (source >= 0) {
		const int close_errno = errno;

		close(source);
		errno = close_errno;
	}

	return ret;
}

/* This owns the target, also if it fails */
static int add_directory(struct copy *copy, const char *path, char *target)
{
	struct item *item = target ? malloc(sizeof(*item)) : NULL;

	if (!item) {
		free(target);
		errno = ENOMEM;
		return -1;
	}

	*item = (struct item){.path = path, .target = target, .next = copy->directories};
	copy->directories = item;

	return 0;
}

static int copy_entry(struct copy *copy, const struct item *directory, const char *name)
{
	int ret = -1;
	char *path = ocre_util_path("%s/%s", directory->path, name);
	char *target = path ? ocre_util_path("%s/%s", directory->target, name) : NULL;

	if (!target) {
		free(path);
		errno = ENOMEM;
		return -1;
	}

	const struct ocre_oci_file *file = ocre_oci_files_find(&copy->files->table, path);

	/* free() can change errno on some systems */

	const int find_errno = errno;

	free(path);
	errno = find_errno;

	if (!file) {
		/* A link that leads to nothing cannot be used in the image either */

		ret = errno == ENOENT ? 0 : -1;
	} else if (copy->count++ == CONFIG_OCRE_IMAGE_MAX_FILES) {
		errno = ELOOP;
	} else if (file->type != OCRE_OCI_DIRECTORY) {
		ret = copy_file(copy, file, target);
	} else if (!mkdir(target, 0755)) {
		return add_directory(copy, file->path, target);
	}

	const int saved_errno = errno;

	free(target);
	errno = saved_errno;

	return ret;
}

static void free_item(struct item *item)
{
	free(item->target);
	free(item);
}

int ocre_container_files_copy(const struct ocre_image_files *files, const char *path, const char *target,
			      struct ocre_error *error)
{
	int ret = -1;
	struct copy copy = {.files = files};
	const struct ocre_oci_file *directory = files ? ocre_oci_files_find(&files->table, path) : NULL;

	if (directory ? directory->type != OCRE_OCI_DIRECTORY : !files || errno == ENOENT) {
		return 0;
	}

	copy.buffer = directory ? malloc(COPY_SIZE) : NULL;

	if (copy.buffer) {
		ret = add_directory(&copy, directory->path, strdup(target));
	} else {
		errno = ENOMEM;
	}

	while (!ret && copy.directories) {
		const char *name;
		struct item *item = copy.directories;

		copy.directories = item->next;

		for (unsigned int i = 0; !ret && (name = ocre_oci_files_get_child(&files->table, item->path, i)); i++) {
			ret = copy_entry(&copy, item, name);
		}

		if (!ret) {
			ocre_util_sync_directory(item->target);
		}

		const int saved_errno = errno;

		free_item(item);
		errno = saved_errno;
	}

	if (ret) {
		LOG_ERR("Failed to copy '%s' of the image to '%s': errno=%d", path, target, errno);

		if (errno == ELOOP) {
			ocre_error_set(error, OCRE_ERROR_FAILED,
				       "The links in '%s' of the image lead to more than %d files", path,
				       CONFIG_OCRE_IMAGE_MAX_FILES);
		} else {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to copy '%s' of the image: %s", path,
				       strerror(errno));
		}
	}

	while (copy.directories) {
		struct item *item = copy.directories;

		copy.directories = item->next;
		free_item(item);
	}

	free(copy.buffer);

	return ret;
}
