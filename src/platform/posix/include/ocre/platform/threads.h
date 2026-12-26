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
 * Nothing is needed here, because the system allocates these threads when they are created, and frees them itself.
 */

static inline void ocre_platform_wait_container_threads(void)
{
}

#endif /* OCRE_PLATFORM_THREADS_H */
