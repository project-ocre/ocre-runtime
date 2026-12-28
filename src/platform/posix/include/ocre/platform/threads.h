/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_THREADS_H
#define OCRE_PLATFORM_THREADS_H

/**
 * @brief Wait until the threads that the containers created have ended in the system
 *
 * The runtime engine calls it when no container runs anymore, before it is destroyed.
 *
 * Nothing is needed here, because the system allocates these threads when they are created, and frees them itself.
 */
static inline void ocre_platform_wait_container_threads(void)
{
}

/**
 * @brief Lower the priority of this thread, for the program of a container
 *
 * Nothing is needed here, because the system shares the processor among all the threads.
 *
 * @return The priority before, for ocre_platform_set_priority()
 */
static inline int ocre_platform_lower_priority(void)
{
	return 0;
}

/**
 * @brief Set the priority of this thread again, after ocre_platform_lower_priority(). Nothing is needed here.
 */
static inline void ocre_platform_set_priority(int priority)
{
	(void)priority;
}

#endif /* OCRE_PLATFORM_THREADS_H */
