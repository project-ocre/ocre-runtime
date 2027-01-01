/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>
#include <unistd.h>

#include <unity.h>

#include "worker.h"

static void *worker_main(void *arg)
{
	struct worker *worker = arg;

	__atomic_store_n(&worker->started, true, __ATOMIC_SEQ_CST);

	worker->result = worker->func(worker->arg);

	__atomic_store_n(&worker->finished, true, __ATOMIC_SEQ_CST);

	return NULL;
}

void worker_start(struct worker *worker, int (*func)(void *arg), void *arg)
{
	memset(worker, 0, sizeof(*worker));
	worker->func = func;
	worker->arg = arg;

	TEST_ASSERT_EQUAL_INT(0, pthread_create(&worker->thread, NULL, worker_main, worker));
}

bool worker_wait_blocked(struct worker *worker)
{
	/* The thread could only wait for a lock that another one has. So nobody else can be able to run. */

	for (;;) {
		if (__atomic_load_n(&worker->finished, __ATOMIC_SEQ_CST)) {
			return false;
		}

		if (__atomic_load_n(&worker->started, __ATOMIC_SEQ_CST) && worker_others_sleep()) {
			return !__atomic_load_n(&worker->finished, __ATOMIC_SEQ_CST);
		}

		/* On the boards, the others can have a lower priority. So it is not enough to yield. */

		usleep(OCRE_TEST_WORKER_PAUSE);
	}
}

int worker_join(struct worker *worker)
{
	TEST_ASSERT_EQUAL_INT(0, pthread_join(worker->thread, NULL));

	return worker->result;
}
