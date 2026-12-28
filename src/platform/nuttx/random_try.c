/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <sys/random.h>
#include <sys/types.h>

#include <ocre/platform/config.h>
#include <ocre/platform/random.h>

/*
 * Which device has numbers that nobody can predict. NuttX does not tell this while it runs, only its options do:
 *
 * - /dev/random only exists if there is a generator in the hardware.
 * - /dev/urandom can use the same generator, or the entropy pool. The pool also gives numbers when it has collected too
 *   little, and nobody can ask it. So it only counts if the board fills it before anything else runs.
 *
 * In all the other cases, /dev/urandom calculates the numbers, and they are the same after each start.
 */

#if defined(CONFIG_DEV_RANDOM)
#define SECURE_DEVICE GRND_RANDOM
#elif defined(CONFIG_DEV_URANDOM_ARCH) ||                                                                              \
	(defined(CONFIG_DEV_URANDOM_RANDOM_POOL) && defined(CONFIG_BOARD_INITRNGSEED)) ||                              \
	defined(CONFIG_OCRE_VFS_RANDOM_TEST)
#define SECURE_DEVICE 0
#endif

static int get_secure(void *buffer, size_t size)
{
#ifdef SECURE_DEVICE
	char *p = buffer;

	while (size) {
		ssize_t n = getrandom(p, size, SECURE_DEVICE);

		if (n > 0) {
			p += n;
			size -= n;
		} else if (!n || errno != EINTR) {
			return n ? -errno : -EIO;
		}
	}

	return 0;
#else
	return -ENOTSUP;
#endif
}

int ocre_platform_random_try(void *buffer, size_t size, bool secure)
{
	int rc = get_secure(buffer, size);

	if (rc && !secure) {
		return ocre_platform_random(buffer, size) ? -EIO : 0;
	}

	return rc;
}
