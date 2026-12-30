/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_SHARED_HEAP_H
#define OCRE_TEST_SHARED_HEAP_H

#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/stat.h>

/* On Linux, the shared heap of the programs stays in the memory until the next boot. Returns 0 if there was one. */
static inline int remove_shared_heap(const char *workdir)
{
	char path[4096];
	char name[96];
	char id[33] = "";
	struct stat st;
	int ret = -1;

	/* The name has what is in this file, and which directory it is */

	snprintf(path, sizeof(path), "%s/shared-heap", workdir);

	FILE *file = fopen(path, "r");

	if (!file) {
		return -1;
	}

	if (fread(id, 1, sizeof(id) - 1, file) == sizeof(id) - 1 && !stat(workdir, &st)) {
		snprintf(name, sizeof(name), "/ocre-shared-heap-%s-%jx-%jx", id, (uintmax_t)st.st_dev,
			 (uintmax_t)st.st_ino);
		ret = shm_unlink(name);
	}

	fclose(file);

	return ret;
}

#endif /* OCRE_TEST_SHARED_HEAP_H */
