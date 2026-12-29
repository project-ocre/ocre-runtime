/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef FAKE_UTIL_H
#define FAKE_UTIL_H

#include <stddef.h>

#define ARG_UNUSED(argument)		   (void)(argument)

#define MIN(a, b)			   ((a) < (b) ? (a) : (b))

#define ARRAY_SIZE(array)		   (sizeof(array) / sizeof((array)[0]))

#define CONTAINER_OF(pointer, type, field) ((type *)((char *)(pointer) - offsetof(type, field)))

/* 1 if it is defined as 1, and otherwise 0. As in Zephyr. */

#define IS_ENABLED(config)		   FAKE_IS_ENABLED1(config)
#define FAKE_IS_ENABLED1(value)		   FAKE_IS_ENABLED2(FAKE_ENABLED_##value)
#define FAKE_ENABLED_1			   0,
#define FAKE_IS_ENABLED2(argument)	   FAKE_IS_ENABLED3(argument 1, 0)
#define FAKE_IS_ENABLED3(a, b, ...)	   b

#endif /* FAKE_UTIL_H */
