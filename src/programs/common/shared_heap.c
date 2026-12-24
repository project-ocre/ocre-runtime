/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "shared_heap.h"

void *ocre_shared_heap_map(const char *workdir, size_t size)
{
	char name[96];
	struct stat st;
	void *memory = MAP_FAILED;

	/* The path of the directory can be too long for a name, and there can be more than one for the same directory
	 */

	if (stat(workdir, &st)) {
		fprintf(stderr, "Failed to check directory '%s': %s\n", workdir, strerror(errno));
		return NULL;
	}

	snprintf(name, sizeof(name), "/ocre-shared-heap-%jx-%jx", (uintmax_t)st.st_dev, (uintmax_t)st.st_ino);

	int fd = shm_open(name, O_RDWR | O_CREAT | O_CLOEXEC, 0600);

	/* Any user can create it before us, but then it is not ours */

	if (fd >= 0 && !fstat(fd, &st) && st.st_uid != geteuid()) {
		errno = EPERM;
	} else if (fd >= 0 && !ftruncate(fd, size)) {
		/* This does not change it if it already has this size */

		memory = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	}

	if (memory == MAP_FAILED) {
		fprintf(stderr, "Failed to get the shared memory '%s': %s\n", name, strerror(errno));
	}

	if (fd >= 0) {
		close(fd);
	}

	return memory == MAP_FAILED ? NULL : memory;
}
