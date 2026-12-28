/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* For the locks of an open file, and for addresses that do not fit in a long */

#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include <ocre/error.h>
#include <ocre/platform/mmio.h>

/*
 * The registers come from a UIO device, /dev/uioN, if there is one that has them. The administrator chooses these
 * registers, and who can use them. Otherwise they come from /dev/mem, which has all of them, and is usually for root.
 */

/* The unit tests have their own */

#ifndef OCRE_LINUX_DEV
#define OCRE_LINUX_DEV "/dev"
#endif

#ifndef OCRE_LINUX_UIO
#define OCRE_LINUX_UIO "/sys/class/uio"
#endif

/* The maximum of the kernel */

#define UIO_MAPS 5

struct ocre_platform_mmio {
	int fd; /* Has the lock */
	void *pages;
	size_t size;
};

/* Where to map the registers from */

struct source {
	char path[sizeof(OCRE_LINUX_DEV "/uio") + 10];
	off_t offset;	  /* For mmap() */
	uint64_t address; /* What is there */
};

/* Returns false if there is no such file */
static bool read_number(unsigned int device, unsigned int map, const char *name, uint64_t *number)
{
	char path[PATH_MAX];
	unsigned long long value;

	snprintf(path, sizeof(path), OCRE_LINUX_UIO "/uio%u/maps/map%u/%s", device, map, name);

	FILE *file = fopen(path, "re");
	if (!file) {
		return false;
	}

	const bool valid = fscanf(file, "%llx", &value) == 1;

	fclose(file);
	*number = valid ? value : 0;

	return valid;
}

/* Returns 1 if this device has all the registers, and -EINVAL if it has only some of them */
static int look_in_device(unsigned int device, uint64_t address, size_t size, struct source *source)
{
	const uint64_t last = address + size - 1;
	uint64_t start, map_size;

	for (unsigned int i = 0; i < UIO_MAPS && read_number(device, i, "addr", &start); i++) {
		if (!read_number(device, i, "size", &map_size) || !map_size || last < start ||
		    address > start + map_size - 1) {
			continue;
		}

		snprintf(source->path, sizeof(source->path), OCRE_LINUX_DEV "/uio%u", device);

		/* This is how the kernel knows which map it is. It always starts with the first register. */

		source->offset = (off_t)i * sysconf(_SC_PAGESIZE);
		source->address = start;

		return address >= start && last <= start + map_size - 1 ? 1 : -EINVAL;
	}

	return 0;
}

/* Two devices can be in the same page, and then both have it. Always take the same one, because the lock is there.
 * Returns the same as look_in_device().
 */
static int find_device(uint64_t address, size_t size, struct source *source)
{
	unsigned int lowest = UINT_MAX;
	int result = 0;
	const struct dirent *entry;
	DIR *dir = opendir(OCRE_LINUX_UIO);

	while (dir && (entry = readdir(dir))) {
		struct source candidate;
		unsigned int device;

		if (sscanf(entry->d_name, "uio%u", &device) != 1) {
			continue;
		}

		const int rc = look_in_device(device, address, size, &candidate);

		if (rc && (!result || (rc > 0 && result < 0) || (rc == result && device < lowest))) {
			*source = candidate;
			result = rc;
			lowest = device;
		}
	}

	if (dir) {
		closedir(dir);
	}

	return result;
}

/* Nothing in the kernel prevents that two programs use the same registers. So the bytes of the file with their
 * addresses are locked. The kernel removes the lock when the file is closed, also if the process crashes.
 */
static int take_registers(int fd, uint64_t address, size_t size, bool read_only, struct ocre_error *error)
{
	struct flock lock = {
		/* The other type needs a file that can be written */
		.l_type = read_only ? F_RDLCK : F_WRLCK,
		.l_whence = SEEK_SET,
		.l_start = (off_t)address,
		.l_len = (off_t)size,
	};
	struct flock other = lock;

	const int rc = fcntl(fd, F_OFD_SETLK, &lock) ? errno : 0;
	if (rc && rc != EAGAIN && rc != EACCES) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to lock the registers: %s", strerror(rc));
		return -rc;
	}

	/* This finds the other one after a failure, and also somebody else who only reads */

	other.l_type = F_WRLCK;

	if (!fcntl(fd, F_OFD_GETLK, &other) && other.l_type == F_UNLCK) {
		if (!rc) {
			return 0;
		}

		/* It was released just now */

		other = lock;
	}

	ocre_error_set(error, OCRE_ERROR_FAILED, "A container already has the registers from 0x%llx to 0x%llx",
		       (unsigned long long)other.l_start, (unsigned long long)(other.l_start + other.l_len - 1));

	return -EBUSY;
}

int ocre_platform_mmio_open(uintptr_t address, size_t size, bool read_only, struct ocre_platform_mmio **mapping,
			    uintptr_t *registers, struct ocre_error *error)
{
	struct source source;

	int rc = find_device(address, size, &source);
	if (rc < 0) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Only some of the registers belong to '%s'", source.path);
		return rc;
	}

	if (!rc) {
		snprintf(source.path, sizeof(source.path), "%s", OCRE_LINUX_DEV "/mem");
		source.address = address & ~((uint64_t)sysconf(_SC_PAGESIZE) - 1);
		source.offset = (off_t)source.address;
	}

	struct ocre_platform_mmio *mmio = calloc(1, sizeof(*mmio));
	if (!mmio) {
		return -ENOMEM;
	}

	/* On some processors, only O_SYNC prevents that the registers are in the cache */

	mmio->fd = open(source.path, (read_only ? O_RDONLY : O_RDWR) | O_SYNC | O_CLOEXEC);
	if (mmio->fd < 0) {
		rc = -errno;
		ocre_error_set(error, OCRE_ERROR_FAILED, "Cannot use '%s': %s", source.path, strerror(-rc));
		free(mmio);
		return rc;
	}

	rc = take_registers(mmio->fd, address, size, read_only, error);
	if (rc) {
		goto error;
	}

	mmio->size = (size_t)(address - source.address) + size;
	mmio->pages =
		mmap(NULL, mmio->size, PROT_READ | (read_only ? 0 : PROT_WRITE), MAP_SHARED, mmio->fd, source.offset);
	if (mmio->pages == MAP_FAILED) {
		rc = -errno;
		ocre_error_set(error, OCRE_ERROR_FAILED, "Cannot use the registers from 0x%llx to 0x%llx of '%s': %s",
			       (unsigned long long)address, (unsigned long long)(address + size - 1), source.path,
			       strerror(-rc));
		goto error;
	}

	*registers = (uintptr_t)mmio->pages + (uintptr_t)(address - source.address);
	*mapping = mmio;

	return 0;

error:
	close(mmio->fd);
	free(mmio);

	return rc;
}

void ocre_platform_mmio_close(struct ocre_platform_mmio *mapping)
{
	munmap(mapping->pages, mapping->size);
	close(mapping->fd);
	free(mapping);
}
