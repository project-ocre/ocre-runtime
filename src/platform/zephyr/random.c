/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/random/random.h>

#include <ocre/platform/random.h>

int ocre_platform_random(void *buffer, size_t size)
{
	sys_rand_get(buffer, size);

	return 0;
}
