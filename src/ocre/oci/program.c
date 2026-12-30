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

#include <ocre/error.h>

#include "../util/directory.h"
#include "document.h"
#include "files.h"
#include "layer.h"
#include "program.h"
#include "text.h"

#ifndef O_CLOEXEC
/* There are no other processes, for example on Zephyr */
#define O_CLOEXEC 0
#endif

/* Our own runtime engine runs the programs of this system */
#define DEFAULT_SYSTEM "wasip1/"

char *ocre_oci_program_get_path(const char *workdir, const char *word, struct ocre_error *error)
{
	char *path = ocre_util_path("%s/%s", *word == '/' || !workdir ? "" : workdir, word);

	if (!path) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is not enough memory");
		return NULL;
	}

	if (ocre_oci_clean_path(path) || !*path) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "'%.256s' cannot be the path of a program in the image", word);
		free(path);
		return NULL;
	}

	return path;
}

static bool has_ending(const char *path, const char *ending)
{
	const size_t len = strlen(path);
	const size_t ending_len = strlen(ending);

	return len > ending_len && !strcmp(path + len - ending_len, ending);
}

const struct ocre_oci_file *ocre_oci_program_find(const struct ocre_oci_files *files, const char *path,
						  struct ocre_error *error)
{
	const struct ocre_oci_file *found = ocre_oci_files_find(files, path);

	if (!found && errno == ENOMEM) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is not enough memory");
		return NULL;
	}

	if (found && found->type == OCRE_OCI_FILE) {
		return found;
	}

	/* The path is often only wrong. If the image has a program, the message says where. */

	for (size_t i = 0; i < files->count; i++) {
		const struct ocre_oci_file *file = &files->files[i];

		if (file->type == OCRE_OCI_FILE &&
		    (has_ending(file->path, ".wasm") || has_ending(file->path, ".aot"))) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "The image has no file '/%.256s'. It has: '/%.256s'",
				       path, file->path);
			return NULL;
		}
	}

	ocre_error_set(error, OCRE_ERROR_FAILED, "The image has no file '/%.256s'", path);

	return NULL;
}

int ocre_oci_program_read(const char *layer_path, uint64_t offset, uint64_t size, const char *path,
			  const char *platform, struct ocre_error *error)
{
	char head[OCRE_OCI_PROGRAM_HEAD_SIZE];
	ssize_t count = -1;
	const int fd = open(layer_path, O_RDONLY | O_CLOEXEC);
	int saved_errno = errno;

	if (fd >= 0) {
		if (lseek(fd, (off_t)offset, SEEK_SET) == (off_t)offset) {
			count = read(fd, head, size < sizeof(head) ? (size_t)size : sizeof(head));
		}

		saved_errno = errno;
		close(fd);
	}

	if (count < 0) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The image cannot be read: %s", strerror(saved_errno));
		return -1;
	}

	/* What another runtime engine runs can be anything, but it has to be there */

	if (strncmp(platform, DEFAULT_SYSTEM, strlen(DEFAULT_SYSTEM))) {
		if (!size) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "'/%.256s' is empty", path);
		}

		return size ? 0 : -1;
	}

	return ocre_oci_program_check(path, head, (size_t)count, ocre_oci_is_compiled(platform), error) ? -1 : 0;
}
