/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_THREADS_H
#define OCRE_PLATFORM_THREADS_H

/* Wait until the threads that the containers created have ended in the system. The runtime engine calls it when no
 * container runs anymore, before it is destroyed.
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

#endif /* OCRE_PLATFORM_THREADS_H */
