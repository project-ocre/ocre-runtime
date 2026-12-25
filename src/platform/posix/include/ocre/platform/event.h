/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_EVENT_H
#define OCRE_PLATFORM_EVENT_H

#include <sys/eventfd.h>

/* A file descriptor to wake up a thread that is in poll(): it can be read from raise until drain. Close it with
 * close().
 */

static inline int ocre_platform_event_create(void)
{
	return eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
}

static inline void ocre_platform_event_raise(int event)
{
	eventfd_write(event, 1);
}

static inline void ocre_platform_event_drain(int event)
{
	eventfd_t value;

	eventfd_read(event, &value);
}

#endif /* OCRE_PLATFORM_EVENT_H */
