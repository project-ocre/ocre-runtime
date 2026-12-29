/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdint.h>
#include <errno.h>
#include <stdio.h>
#include <unistd.h>

#include <sys/types.h>
#include <sys/stat.h>

#include <ocre/platform/file.h>
#include <ocre/platform/log.h>
#include <ocre/platform/memory.h>

LOG_MODULE_REGISTER(file_alloc_fread, CONFIG_OCRE_LOG_LEVEL);

/* How much there is to load. Returns 0 if the file does not have it. */
static size_t get_size(uint64_t file_size, uint64_t offset, size_t size)
{
	if (offset >= file_size || size > file_size - offset || (!size && file_size - offset > SIZE_MAX)) {
		return 0;
	}

	return size ? size : (size_t)(file_size - offset);
}

void *ocre_platform_load_file(const char *path, uint64_t offset, size_t *size)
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
		LOG_ERR("'%s' is not a regular file", path);
		errno = EINVAL;
		return NULL;
	}

	FILE *fp = fopen(path, "rb");
	if (!fp) {
		save_errno = errno;
		LOG_ERR("Failed to open file '%s': errno=%d", path, save_errno);
		errno = save_errno;
		return NULL;
	}

	if (fstat(fileno(fp), &finfo) < 0) {
		save_errno = errno;
		LOG_ERR("Failed to get file info: errno=%d", save_errno);
		goto error;
	}

	const size_t length = get_size((uint64_t)finfo.st_size, offset, *size);

	if (!length) {
		LOG_ERR("File '%s' does not have %zu bytes at this place", path, *size);
		save_errno = EINVAL;
		goto error;
	}

	buffer = ocre_platform_malloc(length);
	if (!buffer) {
		LOG_ERR("Failed to allocate memory for file buffer size=%zu", length);
		save_errno = ENOMEM;
		goto error;
	}

	if (offset && fseeko(fp, (off_t)offset, SEEK_SET)) {
		save_errno = errno;
		LOG_ERR("Failed to go to the start of the program: errno=%d", save_errno);
		goto error;
	}

	/* fread() reads until it has everything, or until the end */

	errno = 0;

	const size_t done = fread(buffer, 1, length, fp);
	if (done != length) {
		save_errno = errno ? errno : EIO;
		LOG_ERR("Failed to read file: %zu of %zu bytes errno=%d", done, length, save_errno);
		goto error;
	}

	if (fclose(fp)) {
		LOG_ERR("Failed to close file: errno=%d", errno);
	}

	*size = length;

	LOG_INF("File '%s' (size=%zu) loaded successfully", path, length);

	return buffer;

error:
	if (buffer) {
		ocre_platform_free(buffer);
	}

	fclose(fp);
	errno = save_errno;

	return NULL;
}

int ocre_platform_unload_file(void *buffer, size_t size)
{
	ocre_platform_free(buffer);

	return 0;
}
