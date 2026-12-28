/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_THREADS_H
#define OCRE_PLATFORM_THREADS_H

#include <zephyr/kernel.h>

/**
 * @brief Wait until the threads that the containers created have ended in the system
 *
 * The runtime engine calls it when no container runs anymore, before it is destroyed.
 *
 * A thread ends in its container a moment before it ends in Zephyr, which still uses its memory until then.
 */

#if CONFIG_OCRE_CONTAINER_THREADS
void ocre_platform_wait_container_threads(void);
#else
static inline void ocre_platform_wait_container_threads(void)
{
}
#endif

/**
 * @brief Lower the priority of this thread, for the program of a container
 *
 * The thread of a container has the priority of the thread that created it, and this lower one while the program of the
 * container runs.
 *
 * Zephyr always runs the thread with the highest priority. The shell has the lowest one for applications, so a
 * container has to have it too. Then a container that never waits shares the processor with the shell, with
 * CONFIG_TIMESLICING, and everything else goes first. The threads that a container creates also have it: check
 * thread.c.
 *
 * @return The priority before, for ocre_platform_set_priority()
 */
static inline int ocre_platform_lower_priority(void)
{
	const int priority = k_thread_priority_get(k_current_get());

	k_thread_priority_set(k_current_get(), K_LOWEST_APPLICATION_THREAD_PRIO);

	return priority;
}

/**
 * @brief Set the priority of this thread
 *
 * @param priority What ocre_platform_lower_priority() returned
 */
static inline void ocre_platform_set_priority(int priority)
{
	k_thread_priority_set(k_current_get(), priority);
}

#endif /* OCRE_PLATFORM_THREADS_H */
