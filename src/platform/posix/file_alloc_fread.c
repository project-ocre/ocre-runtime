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

	/* fread() reads until it has everything, or until the end */

	errno = 0;

	const size_t done = fread(buffer, 1, file_size, fp);
	if (done != file_size) {
		save_errno = errno ? errno : EIO;
		LOG_ERR("Failed to read file: %zu of %zu bytes errno=%d", done, file_size, save_errno);
		goto error;
	}

	if (fclose(fp)) {
		LOG_ERR("Failed to close file: errno=%d", errno);
	}

	*size = file_size;

	LOG_INF("File '%s' (size=%zu) loaded successfully", path, file_size);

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
