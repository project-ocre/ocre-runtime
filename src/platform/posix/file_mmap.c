/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>

#include <sys/types.h>
#include <sys/stat.h>
#include <sys/mman.h>

#include <ocre/platform/file.h>
#include <ocre/platform/log.h>
#include <ocre/platform/memory.h>

LOG_MODULE_REGISTER(file_mmap, CONFIG_OCRE_LOG_LEVEL);

/* How much there is to load. Returns 0 if the file does not have it. */
static size_t get_size(uint64_t file_size, uint64_t offset, size_t size)
{
	if (offset >= file_size || size > file_size - offset || (!size && file_size - offset > SIZE_MAX)) {
		return 0;
	}

	return size ? size : (size_t)(file_size - offset);
}

/* A mapping can only begin at a page. Returns how much is in front of the program. */
static size_t get_front(uint64_t offset)
{
	return (size_t)(offset % (uint64_t)sysconf(_SC_PAGESIZE));
}

void *ocre_platform_load_file(const char *path, uint64_t offset, size_t *size)
{
	int save_errno;
	void *buffer = NULL;

	if (!path) {
		LOG_ERR("Invalid arguments");
		save_errno = EINVAL;
		goto error_errno;
	}

	/* Opening a FIFO would block until somebody writes to it */

	struct stat finfo;
	if (!stat(path, &finfo) && !S_ISREG(finfo.st_mode)) {
		LOG_DBG("'%s' is not a regular file", path);
		save_errno = EINVAL;
		goto error_errno;
	}

	FILE *fp = fopen(path, "rb");
	if (!fp) {
		save_errno = errno;

		/* The caller tells the user that there is no such image */

		if (save_errno != ENOENT) {
			LOG_ERR("Failed to open file '%s': errno=%d", path, save_errno);
		}

		goto error_errno;
	}

	int fd = fileno(fp);
	if (fd < 0) {
		save_errno = errno;
		LOG_ERR("Failed to get file descriptor (fd=%d): errno=%d", fd, save_errno);
		goto error_close;
	}

	int rc = fstat(fd, &finfo);
	if (rc < 0) {
		save_errno = errno;
		LOG_ERR("Failed to get file info: rc=%d errno=%d", rc, save_errno);
		goto error_close;
	}

	const size_t length = get_size((uint64_t)finfo.st_size, offset, *size);

	if (!length) {
		LOG_ERR("File '%s' does not have %zu bytes at this place", path, *size);
		save_errno = EINVAL;
		goto error_close;
	}

	const size_t front = get_front(offset);

	buffer = mmap(NULL, front + length, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, (off_t)(offset - front));
	if (!buffer || buffer == MAP_FAILED) {
		save_errno = errno;
		LOG_ERR("Failed to mmap file %zu errno=%d", length, errno);
		goto error_close;
	}

	if (fclose(fp) != 0) {
		LOG_ERR("Failed to close file errno=%d", errno);
	}

	*size = length;

	LOG_INF("File '%s' (size=%zu) mmapped successfully", path, length);

	return (char *)buffer + front;

error_close:
	fclose(fp);

error_errno:
	errno = save_errno;

	return NULL;
}

int ocre_platform_unload_file(void *buffer, size_t size)
{
	if (!buffer) {
		return 0;
	}

	const size_t front = get_front((uintptr_t)buffer);

	if (munmap((char *)buffer - front, front + size)) {
		int save_errno = errno;
		LOG_ERR("Failed to munmap file errno=%d", save_errno);
		errno = save_errno;
		return -1;
	}

	return 0;
}
