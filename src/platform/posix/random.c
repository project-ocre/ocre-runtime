/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <sys/random.h>
#include <sys/types.h>

#include <ocre/platform/random.h>

int ocre_platform_random(void *buffer, size_t size)
{
	char *p = buffer;

	while (size) {
		ssize_t n = getrandom(p, size, 0);
		if (n < 0 && errno != EINTR) {
			return -1;
		}

		if (n > 0) {
			p += n;
			size -= n;
		}
	}

	return 0;
}
