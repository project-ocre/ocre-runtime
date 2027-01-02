/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>

#include "worker.h"

/* The idle thread is always ready. This also looks at the threads of the system: one of them could bring the data that
 * a function waits for.
 */
static void look(const struct k_thread *thread, void *arg)
{
	bool *all_sleep = arg;
	const k_tid_t tid = (k_tid_t)thread;

	if (tid != k_current_get() && k_thread_priority_get(tid) != K_IDLE_PRIO &&
	    !(thread->base.thread_state & (_THREAD_PENDING | _THREAD_SLEEPING | _THREAD_SUSPENDED | _THREAD_DEAD))) {
		*all_sleep = false;
	}
}

bool worker_others_sleep(void)
{
	bool all_sleep = true;

	/* Nobody else can run until it has looked at all of them. Printing never waits. */

	k_thread_foreach(look, &all_sleep);

	return all_sleep;
}

static void count_one(const struct k_thread *thread, void *arg)
{
	int *count = arg;

	*count += !(thread->base.thread_state & _THREAD_DEAD);
}

int worker_count_threads(void)
{
	int count = 0;

	k_thread_foreach(count_one, &count);

	return count;
}

void worker_compute(void)
{
	k_busy_wait(100);
}
