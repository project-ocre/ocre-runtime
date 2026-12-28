/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>

#include <zephyr/random/random.h>

#include <ocre/platform/random.h>

/* Zephyr also counts the generator of native_sim as a source for keys, but its numbers are always the same ones */

#if defined(CONFIG_CSPRNG_ENABLED) && !defined(CONFIG_TEST_CSPRNG_GENERATOR) && !defined(CONFIG_FAKE_ENTROPY_NATIVE_SIM)
#define HAS_SECURE_SOURCE
#endif

static int get_secure(void *buffer, size_t size)
{
#if defined(HAS_SECURE_SOURCE)
	return sys_csrand_get(buffer, size);
#elif defined(CONFIG_OCRE_VFS_RANDOM_TEST)
	sys_rand_get(buffer, size);

	return 0;
#else
	return -ENOTSUP;
#endif
}

int ocre_platform_random_try(void *buffer, size_t size, bool secure)
{
	int rc = get_secure(buffer, size);

	if (rc && !secure) {
		sys_rand_get(buffer, size);

		return 0;
	}

	return rc;
}
