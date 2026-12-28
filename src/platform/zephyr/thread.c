/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>

#include <platform_api_vmcore.h>

/* The threads that a container creates have the priority of the container. The runtime engine has a fixed one for them,
 * which is higher than the one of the shell. Use its implementation, but with another value.
 */

#undef BH_THREAD_DEFAULT_PRIORITY
#define BH_THREAD_DEFAULT_PRIORITY K_LOWEST_APPLICATION_THREAD_PRIO

#include <zephyr_thread.c>
