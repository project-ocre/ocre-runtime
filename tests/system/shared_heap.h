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
	char name[64];
	struct stat st;

	if (stat(workdir, &st)) {
		return -1;
	}

	snprintf(name, sizeof(name), "/ocre-shared-heap-%jx-%jx", (uintmax_t)st.st_dev, (uintmax_t)st.st_ino);

	return shm_unlink(name);
}

#endif /* OCRE_TEST_SHARED_HEAP_H */
