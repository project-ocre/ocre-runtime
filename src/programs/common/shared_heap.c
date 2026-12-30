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
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <unistd.h>

#include "shared_heap.h"

#define ID_FILE "shared-heap"
#define ID_SIZE 16 /* In bytes. The file has two digits for each one. */

/* Get the random ID of the working directory, and create it the first time. The number of the file in the file system
 * is not enough: the next one can get the same number, and then the memory of the directory that was removed. The ID is
 * not enough either, because a copy of the directory has it too. So both are in the name. It is the number of the
 * directory, and not the one of the file, because a copy can have links to the same files.
 */
static int get_id(const char *workdir, char *id, struct stat *directory)
{
	int ret = -1;

	const int dir = open(workdir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	const int fd = dir < 0 ? -1 : openat(dir, ID_FILE, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);

	/* Another container can be about to do the same */

	if (fd >= 0 && !flock(fd, LOCK_EX) && !fstat(dir, directory)) {
		uint8_t random[ID_SIZE];

		if (pread(fd, id, 2 * ID_SIZE, 0) == 2 * ID_SIZE && strspn(id, "0123456789abcdef") >= 2 * ID_SIZE) {
			ret = 0;
		} else if (getrandom(random, sizeof(random), 0) == sizeof(random)) {
			for (int i = 0; i < ID_SIZE; i++) {
				snprintf(id + 2 * i, 3, "%02x", random[i]);
			}

			ret = pwrite(fd, id, 2 * ID_SIZE, 0) == 2 * ID_SIZE ? 0 : -1;
		}
	}

	const int saved_errno = errno;

	if (fd >= 0) {
		close(fd);
	}

	if (dir >= 0) {
		close(dir);
	}

	errno = saved_errno;

	return ret;
}

void *ocre_shared_heap_map(const char *workdir, size_t size)
{
	char name[96];
	char id[2 * ID_SIZE + 1] = {0};
	struct stat st = {0};
	void *memory = MAP_FAILED;

	if (get_id(workdir, id, &st)) {
		fprintf(stderr, "Failed to use the file '%s/" ID_FILE "': %s\n", workdir, strerror(errno));
		return NULL;
	}

	snprintf(name, sizeof(name), "/ocre-shared-heap-%s-%jx-%jx", id, (uintmax_t)st.st_dev, (uintmax_t)st.st_ino);

	int fd = shm_open(name, O_RDWR | O_CREAT | O_CLOEXEC, 0600);

	/* Any user can create it before us, but then it is not ours */

	if (fd >= 0 && !fstat(fd, &st) && st.st_uid != geteuid()) {
		errno = EPERM;
	} else if (fd >= 0) {
		/* This does not change what is already there. Without space, a container would end at its first write.
		 */

		const int error = posix_fallocate(fd, 0, size);

		if (error) {
			errno = error;
		} else {
			memory = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
		}
	}

	if (memory == MAP_FAILED) {
		fprintf(stderr, "Failed to get the shared memory '%s': %s\n", name, strerror(errno));
	}

	if (fd >= 0) {
		close(fd);
	}

	return memory == MAP_FAILED ? NULL : memory;
}
