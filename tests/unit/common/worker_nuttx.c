/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <sched.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <nuttx/fs/ioctl.h>
#include <nuttx/sched.h>

#include "worker.h"

/* The idle task is always ready. This also looks at the threads of the system: one of them could bring the data that a
 * function waits for.
 */
static void look(struct tcb_s *tcb, void *arg)
{
	bool *all_sleep = arg;

	if (tcb->pid != 0 && tcb->pid != gettid() && tcb->task_state < FIRST_BLOCKED_STATE) {
		*all_sleep = false;
	}
}

bool worker_others_sleep(void)
{
	int space = 1;
	bool all_sleep = true;

	fflush(stdout);

	/* Nobody else can run until the end */

	sched_lock();

	/* Who prints waits if there is no space for it. That is no reason to be blocked. Not every console knows it. */

	if (ioctl(STDOUT_FILENO, FIONSPACE, &space)) {
		space = 1;
	}

	nxsched_foreach(look, &all_sleep);
	sched_unlock();

	return all_sleep && space > 0;
}

static void count_one(struct tcb_s *tcb, void *arg)
{
	int *count = arg;

	(*count)++;
}

int worker_count_threads(void)
{
	int count = 0;

	nxsched_foreach(count_one, &count);

	return count;
}

void worker_compute(void)
{
}
