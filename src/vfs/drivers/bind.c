/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifdef __linux__
#define _GNU_SOURCE /* O_PATH */
#endif

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>

#include <sys/stat.h>
#include <unistd.h>

#include "../drivers.h"

/*
 * A file or a directory of the host. The engine serves directories. Here are only files and character devices.
 */

#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif

#ifndef O_NOCTTY
#define O_NOCTTY 0
#endif

struct bind_mount {
	char *src; /* Without symbolic links, if the system has them */
	bool read_only;
	enum ocre_vfs_type type;
};

struct bind_file {
	int fd;
	bool is_device;
};

static int to_vfs_stat(const struct stat *host, struct ocre_vfs_stat *st)
{
	if (S_ISREG(host->st_mode)) {
		st->type = OCRE_VFS_REGULAR_FILE;
		st->size = host->st_size;
	} else if (S_ISDIR(host->st_mode)) {
		st->type = OCRE_VFS_DIRECTORY;
	} else if (S_ISCHR(host->st_mode)) {
		st->type = OCRE_VFS_CHARACTER_DEVICE;
	} else {
		return -EINVAL;
	}

	st->mtime = (uint64_t)host->st_mtim.tv_sec * 1000000000 + host->st_mtim.tv_nsec;

	return 0;
}

/*
 * If the source is inside of a directory that a container can write, the container could replace it by a symbolic link
 * to any file of the host. So the links are only followed once, when the container is created. After that, there must
 * be none in the whole path.
 */

#ifdef O_PATH

static char *resolve(const char *path)
{
	return realpath(path, NULL);
}

/* Opens the directory of the path. Then name is the last part of the path. */

static int open_parent(const char *path, const char **name)
{
	char part[NAME_MAX + 1];
	int dir = open("/", O_PATH | O_DIRECTORY | O_CLOEXEC);

	path += strspn(path, "/");

	for (const char *slash = strchr(path, '/'); dir >= 0 && slash; slash = strchr(path, '/')) {
		const size_t len = slash - path;

		if (len >= sizeof(part)) {
			close(dir);
			return -ENAMETOOLONG;
		}

		memcpy(part, path, len);
		part[len] = '\0';

		/* With O_DIRECTORY, a link is not a directory */

		int next = openat(dir, part, O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		int error = errno;

		close(dir);
		errno = error;
		dir = next;
		path = slash + 1;
	}

	*name = *path ? path : ".";

	return dir < 0 ? -errno : dir;
}

static int open_path(const char *path, int flags)
{
	const char *name;
	int dir = open_parent(path, &name);

	if (dir < 0) {
		return dir;
	}

	int fd = openat(dir, name, flags | O_NOFOLLOW);
	int rc = fd < 0 ? -errno : fd;

	close(dir);

	return rc;
}

static int stat_path(const char *path, struct ocre_vfs_stat *st)
{
	struct stat host = {0};
	const char *name;
	int dir = open_parent(path, &name);

	if (dir < 0) {
		return dir;
	}

	int rc = fstatat(dir, name, &host, AT_SYMLINK_NOFOLLOW) ? -errno : to_vfs_stat(&host, st);

	close(dir);

	return rc;
}

#else

/* Without O_PATH, this does not look for symbolic links. So a system that has them also needs O_PATH. */

static char *resolve(const char *path)
{
	return strdup(path);
}

static int open_path(const char *path, int flags)
{
	int fd = open(path, flags);

	if (fd < 0) {
		return -errno;
	}

	return fd;
}

static int stat_path(const char *path, struct ocre_vfs_stat *st)
{
	struct stat host = {0};

	/* stat() does not work for "/" */

	if (!strcmp(path, "/")) {
		st->type = OCRE_VFS_DIRECTORY;
		return 0;
	}

	return stat(path, &host) ? -errno : to_vfs_stat(&host, st);
}

#endif

static int bind_mount(const struct ocre_vfs_options *options, void **mnt, struct ocre_error *error)
{
	const char *src = ocre_vfs_option(options, "src");
	const char *read_only = ocre_vfs_option(options, "ro");
	struct ocre_vfs_stat st = {0};

	if (!src || *src != '/' || (read_only && *read_only)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The options are src=PATH, which has to be absolute, and ro");
		return -EINVAL;
	}

	char *resolved = resolve(src);
	int rc = resolved ? stat_path(resolved, &st) : -errno;

	if (rc) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Cannot use '%s': %s", src, strerror(-rc));
		free(resolved);
		return rc;
	}

	struct bind_mount *mount = calloc(1, sizeof(*mount));
	if (!mount) {
		free(resolved);
		return -ENOMEM;
	}

	mount->read_only = read_only;
	mount->type = st.type;
	mount->src = resolved;

	*mnt = mount;

	return 0;
}

static void bind_unmount(void *mnt)
{
	struct bind_mount *mount = mnt;

	free(mount->src);
	free(mount);
}

static const char *bind_directory(void *mnt, bool *read_only)
{
	const struct bind_mount *mount = mnt;

	*read_only = mount->read_only;

	return mount->type == OCRE_VFS_DIRECTORY ? mount->src : NULL;
}

static int bind_open(void *mnt, const char *path, struct ocre_vfs_file *file)
{
	const struct bind_mount *mount = mnt;
	bool writing = file->flags & OCRE_VFS_WRITE;
	int flags = O_NONBLOCK | O_CLOEXEC | O_NOCTTY;
	struct stat host = {0};
	struct ocre_vfs_stat st = {0};

	if (*path) {
		return -ENOTDIR;
	}

	if (mount->read_only && (file->flags & (OCRE_VFS_WRITE | OCRE_VFS_TRUNC))) {
		return -EROFS;
	}

	if (writing) {
		flags |= file->flags & OCRE_VFS_READ ? O_RDWR : O_WRONLY;
	} else if (file->flags & OCRE_VFS_TRUNC && mount->type == OCRE_VFS_REGULAR_FILE) {
		/* POSIX does not define what O_TRUNC does without writing: some systems ignore it, or fail. The
		 * container still cannot write to this file. */

		flags |= O_RDWR;
	} else {
		flags |= O_RDONLY;
	}

	flags |= file->flags & OCRE_VFS_TRUNC ? O_TRUNC : 0;
	flags |= file->flags & OCRE_VFS_APPEND ? O_APPEND : 0;

	struct bind_file *data = calloc(1, sizeof(*data));
	if (!data) {
		return -ENOMEM;
	}

	data->fd = open_path(mount->src, flags);
	if (data->fd < 0) {
		int rc = data->fd == -EAGAIN ? -EBUSY : data->fd;

		free(data);
		return rc;
	}

	/* It could have been replaced by something else */

	int rc = fstat(data->fd, &host) ? -errno : to_vfs_stat(&host, &st);
	if (!rc && st.type == OCRE_VFS_DIRECTORY) {
		rc = -EISDIR;
	}

	if (rc) {
		close(data->fd);
		free(data);
		return rc;
	}

	data->is_device = st.type == OCRE_VFS_CHARACTER_DEVICE;
	file->data = data;

	return 0;
}

static void bind_close(struct ocre_vfs_file *file)
{
	struct bind_file *data = file->data;

	ocre_vfs_unwatch(file);
	close(data->fd);
	free(data);
}

static int set_position(const struct bind_file *data, uint64_t offset)
{
	if (data->is_device) {
		return 0;
	}

	if (offset > INT64_MAX || (uint64_t)(off_t)offset != offset) {
		return -EFBIG;
	}

	return lseek(data->fd, (off_t)offset, SEEK_SET) < 0 ? -errno : 0;
}

static ssize_t bind_read(struct ocre_vfs_file *file, void *buffer, size_t size, uint64_t offset)
{
	const struct bind_file *data = file->data;
	int rc = set_position(data, offset);

	if (rc) {
		return rc;
	}

	ssize_t done = read(data->fd, buffer, size);

	return done < 0 ? -errno : done;
}

static ssize_t bind_write(struct ocre_vfs_file *file, const void *buffer, size_t size, uint64_t offset)
{
	const struct bind_file *data = file->data;
	int rc = set_position(data, offset);

	if (rc) {
		return rc;
	}

	ssize_t done = write(data->fd, buffer, size);

	return done < 0 ? -errno : done;
}

static int bind_poll(struct ocre_vfs_file *file, int64_t *timeout)
{
	const struct bind_file *data = file->data;
	struct pollfd pfd = {.fd = data->fd, .events = POLLIN | POLLOUT};
	int wanted = file->flags & (OCRE_VFS_READ | OCRE_VFS_WRITE);
	int result = 0;

	if (!data->is_device || poll(&pfd, 1, 0) < 0) {
		return wanted;
	}

	if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
		return wanted | OCRE_VFS_HANGUP;
	}

	result |= (pfd.revents & POLLIN) ? OCRE_VFS_READ : 0;
	result |= (pfd.revents & POLLOUT) ? OCRE_VFS_WRITE : 0;

	if (wanted & ~result) {
		ocre_vfs_watch(file, data->fd, wanted & ~result, timeout);
	}

	return result;
}

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static int bind_truncate(struct ocre_vfs_file *file, uint64_t size)
{
	const struct bind_file *data = file->data;

	if (data->is_device) {
		return -EINVAL;
	}

	if (size > INT64_MAX || (uint64_t)(off_t)size != size) {
		return -EFBIG;
	}

	return ftruncate(data->fd, (off_t)size) ? -errno : 0;
}

/* Some filesystems only write to the storage here, or when the file is closed */

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static int bind_sync(struct ocre_vfs_file *file)
{
	const struct bind_file *data = file->data;

	if (data->is_device) {
		return 0;
	}

	return fsync(data->fd) ? -errno : 0;
}

static int bind_stat(void *mnt, const char *path, struct ocre_vfs_stat *st)
{
	const struct bind_mount *mount = mnt;

	return *path ? -ENOTDIR : stat_path(mount->src, st);
}

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static int bind_file_stat(struct ocre_vfs_file *file, struct ocre_vfs_stat *st)
{
	const struct bind_file *data = file->data;
	struct stat host = {0};

	if (fstat(data->fd, &host)) {
		return -errno;
	}

	int rc = to_vfs_stat(&host, st);
	if (rc || data->is_device) {
		return rc;
	}

	/* Some filesystems of Zephyr only update the size when the file is closed. Other files have no end to go to,
	 * such as the ones in /proc. The size from above is the best for these. */

	const off_t size = lseek(data->fd, 0, SEEK_END);

	if (size >= 0) {
		st->size = size;
	}

	return 0;
}

static const char *const bind_protocols[] = {"file", "directory", "device", NULL};

static const char *bind_protocol(void *mnt)
{
	const struct bind_mount *mount = mnt;

	switch (mount->type) {
		case OCRE_VFS_DIRECTORY:
			return mount->read_only ? "directory,ro" : "directory";
		case OCRE_VFS_REGULAR_FILE:
			return mount->read_only ? "file,ro" : "file";
		default:
			return mount->read_only ? "device,ro" : "device";
	}
}

static const char *const bind_options[] = {"src", "ro", NULL};

const struct ocre_vfs_driver ocre_vfs_bind_driver = {
	.name = "bind",
	.options = bind_options,
	.mount = bind_mount,
	.unmount = bind_unmount,
	.directory = bind_directory,
	.open = bind_open,
	.close = bind_close,
	.read = bind_read,
	.write = bind_write,
	.poll = bind_poll,
	.truncate = bind_truncate,
	.sync = bind_sync,
	.stat = bind_stat,
	.file_stat = bind_file_stat,
	.protocols = bind_protocols,
	.protocol = bind_protocol,
};
