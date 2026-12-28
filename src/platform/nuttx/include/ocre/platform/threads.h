/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_THREADS_H
#define OCRE_PLATFORM_THREADS_H

#include <pthread.h>
#include <sched.h>

/**
 * @brief Nothing is needed here
 *
 * The system allocates the threads that the containers create, and frees them itself. Check the one of posix.
 */
static inline void ocre_platform_wait_container_threads(void)
{
}

/**
 * @brief Lower the priority of this thread, for the program of a container
 *
 * The thread of a container has the priority of the thread that created it, and this lower one while the program of the
 * container runs.
 *
 * NuttX always runs the thread with the highest priority. So a container that never waits only gets the time that who
 * controls it does not need. The threads that a container creates get its priority: check thread.c.
 *
 * @return The priority before, for ocre_platform_set_priority(), or negative on failure
 */
static inline int ocre_platform_lower_priority(void)
{
	int policy;
	struct sched_param param;

	if (pthread_getschedparam(pthread_self(), &policy, &param)) {
		return -1;
	}

	if (param.sched_priority > SCHED_PRIORITY_MIN) {
		pthread_setschedprio(pthread_self(), param.sched_priority - 1);
	}

	return param.sched_priority;
}

/**
 * @brief Set the priority of this thread
 *
 * @param priority What ocre_platform_lower_priority() returned. If it is negative, this does nothing.
 */
static inline void ocre_platform_set_priority(int priority)
{
	if (priority >= 0) {
		pthread_setschedprio(pthread_self(), priority);
	}
}

#endif /* OCRE_PLATFORM_THREADS_H */
