/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_SHARED_TIME_H
#define OCRE_TEST_SHARED_TIME_H

#include <pthread.h>
#include <stdint.h>

/**
 * A time of 64 bits that several threads use. The processors of most boards can only read and write 32 bits at once,
 * and Zephyr has no atomic functions for more.
 */
static pthread_mutex_t shared_time_mutex = PTHREAD_MUTEX_INITIALIZER;

/** Returns the new time */
static inline int64_t shared_time_add(int64_t *time, int64_t more)
{
	pthread_mutex_lock(&shared_time_mutex);

	const int64_t now = *time += more;

	pthread_mutex_unlock(&shared_time_mutex);

	return now;
}

static inline int64_t shared_time_get(int64_t *time)
{
	return shared_time_add(time, 0);
}

static inline void shared_time_set(int64_t *time, int64_t now)
{
	pthread_mutex_lock(&shared_time_mutex);
	*time = now;
	pthread_mutex_unlock(&shared_time_mutex);
}

#endif /* OCRE_TEST_SHARED_TIME_H */
