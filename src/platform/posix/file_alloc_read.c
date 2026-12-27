/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

#include <sys/types.h>
#include <sys/stat.h>

#include <ocre/platform/file.h>
#include <ocre/platform/log.h>
#include <ocre/platform/memory.h>

LOG_MODULE_REGISTER(file_alloc_read, CONFIG_OCRE_LOG_LEVEL);

void *ocre_platform_load_file(const char *path, size_t *size)
{
	int save_errno;
	void *buffer = NULL;
	struct stat finfo;

	if (!path) {
		LOG_ERR("Invalid arguments");
		errno = EINVAL;
		return NULL;
	}

	/* Opening a FIFO would block until somebody writes to it */

	if (!stat(path, &finfo) && !S_ISREG(finfo.st_mode)) {
		LOG_DBG("'%s' is not a regular file", path);
		errno = EINVAL;
		return NULL;
	}

	int fd = open(path, O_RDONLY);
	if (fd < 0) {
		save_errno = errno;

		/* The caller tells the user that there is no such image */

		if (save_errno != ENOENT) {
			LOG_ERR("Failed to open file '%s': errno=%d", path, save_errno);
		}

		errno = save_errno;
		return NULL;
	}

	if (fstat(fd, &finfo) < 0) {
		save_errno = errno;
		LOG_ERR("Failed to get file info: errno=%d", save_errno);
		goto error;
	}

	const size_t file_size = finfo.st_size;

	if (!file_size) {
		LOG_ERR("File is empty");
		save_errno = EINVAL;
		goto error;
	}

	buffer = ocre_platform_malloc(file_size);
	if (!buffer) {
		LOG_ERR("Failed to allocate memory for file buffer size=%zu", file_size);
		save_errno = ENOMEM;
		goto error;
	}

	/* A read can return less than what is left */

	size_t done = 0;

	while (done < file_size) {
		ssize_t len = read(fd, (char *)buffer + done, file_size - done);
		if (len < 0 && errno == EINTR) {
			continue;
		}

		if (len <= 0) {
			save_errno = len ? errno : EIO;
			LOG_ERR("Failed to read file: %zu of %zu bytes errno=%d", done, file_size, save_errno);
			goto error;
		}

		done += len;
	}

	if (close(fd)) {
		LOG_ERR("Failed to close file: errno=%d", errno);
	}

	*size = file_size;

	LOG_INF("File '%s' (size=%zu) loaded successfully", path, file_size);

	return buffer;

error:
	if (buffer) {
		ocre_platform_free(buffer);
	}

	close(fd);
	errno = save_errno;

	return NULL;
}

int ocre_platform_unload_file(void *buffer, size_t size)
{
	ocre_platform_free(buffer);

	return 0;
}
