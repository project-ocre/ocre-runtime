/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_EVENT_H
#define OCRE_PLATFORM_EVENT_H

#include <sys/eventfd.h>

/**
 * @file
 * @brief A file descriptor to wake up a thread that is in poll(): it can be read from raise until drain
 */

/**
 * @brief Create an event
 *
 * @return The file descriptor, to be closed with close(). Negative on failure.
 */
static inline int ocre_platform_event_create(void)
{
	return eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
}

/**
 * @brief Let the file descriptor be readable. It does not matter if it already is.
 */
static inline void ocre_platform_event_raise(int event)
{
	eventfd_write(event, 1);
}

/**
 * @brief Let the file descriptor not be readable anymore. It never waits.
 */
static inline void ocre_platform_event_drain(int event)
{
	eventfd_t value;

	eventfd_read(event, &value);
}

#endif /* OCRE_PLATFORM_EVENT_H */
