/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <fcntl.h>
#include <sys/random.h>
#include <sys/types.h>
#include <unistd.h>

#include <ocre/platform/random.h>

/* For the first moments after the start of the computer. GRND_INSECURE does the same, but only since Linux 5.6. */

static int read_urandom(void *buffer, size_t size)
{
	char *p = buffer;
	int rc = 0;

	int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		return -errno;
	}

	while (size && !rc) {
		ssize_t n = read(fd, p, size);

		if (n > 0) {
			p += n;
			size -= n;
		} else if (!n || errno != EINTR) {
			rc = n ? -errno : -EIO;
		}
	}

	close(fd);

	return rc;
}

int ocre_platform_random_try(void *buffer, size_t size, bool secure)
{
	char *p = buffer;

	while (size) {
		ssize_t n = getrandom(p, size, GRND_NONBLOCK);

		if (n >= 0) {
			p += n;
			size -= n;
		} else if (errno == EAGAIN && !secure) {
			return read_urandom(p, size);
		} else if (errno != EINTR) {
			return -errno;
		}
	}

	return 0;
}
