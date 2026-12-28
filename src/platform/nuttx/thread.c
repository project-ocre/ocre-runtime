/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <pthread.h>

/* The threads that a container creates have the priority of the container, as on Linux. By default, NuttX gives every
 * new thread the same one, 100, which is higher.
 *
 * Use the implementation of the engine, but with other attributes for the new threads.
 */

static int ocre_platform_engine_attr_init(pthread_attr_t *attr)
{
	const int rc = pthread_attr_init(attr);

	return rc ? rc : pthread_attr_setinheritsched(attr, PTHREAD_INHERIT_SCHED);
}

#define pthread_attr_init ocre_platform_engine_attr_init
#include <posix_thread.c>
