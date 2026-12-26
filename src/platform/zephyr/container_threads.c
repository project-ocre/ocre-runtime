/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>

#include <zephyr/init.h>
#include <zephyr/kernel.h>

#include <zephyr_thread_pool.h>

#include <ocre/platform/threads.h>

/* On Zephyr, the runtime engine does not allocate the threads that the containers create: the application gives them
 * to it. So they are a part of the firmware, and use RAM also when no container has threads. The runtime engine keeps
 * them when it is initialized again.
 */

WAMR_ZEPHYR_THREAD_POOL_DEFINE(container_threads, CONFIG_OCRE_CONTAINER_THREADS,
			       CONFIG_OCRE_CONTAINER_THREAD_STACK_SIZE);

/* The runtime engine wants this only once, before the first container creates a thread. So it is done before anything
 * can use Ocre. The thread that it gets is only used with the user mode of Zephyr, to allow it to create the other
 * ones.
 */
static int prepare_container_threads(void)
{
	return wamr_zephyr_thread_pool_prepare(&container_threads, k_current_get()) ? -EINVAL : 0;
}

SYS_INIT(prepare_container_threads, POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT);

void ocre_platform_wait_container_threads(void)
{
	for (size_t i = 0; i < container_threads.thread_count; i++) {
		struct k_thread *thread = &container_threads.threads[i];

		/* One that was never created has no stack yet, and cannot be joined */

		if (thread->stack_info.size) {
			k_thread_join(thread, K_FOREVER);
		}
	}
}
