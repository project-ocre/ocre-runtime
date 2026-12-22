/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <unity.h>

#include "worker.h"

static void *worker_main(void *arg)
{
	struct worker *worker = arg;

	__atomic_store_n(&worker->tid, (pid_t)syscall(SYS_gettid), __ATOMIC_SEQ_CST);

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

static bool is_sleeping(pid_t tid)
{
	char path[64];
	char stat[256];

	snprintf(path, sizeof(path), "/proc/self/task/%d/stat", (int)tid);

	int fd = open(path, O_RDONLY);
	if (fd < 0) {
		return false;
	}

	ssize_t len = read(fd, stat, sizeof(stat) - 1);
	close(fd);

	if (len <= 0) {
		return false;
	}

	stat[len] = '\0';

	/* TID (NAME) STATE ... */

	const char *state = strrchr(stat, ')');

	return state && state[1] == ' ' && state[2] == 'S';
}

bool worker_wait_blocked(struct worker *worker)
{
	/* It has to be sleeping several times in a row, so we ignore if it only waits for a lock for a moment */

	int sleeping = 0;

	while (sleeping < 20) {
		if (__atomic_load_n(&worker->finished, __ATOMIC_SEQ_CST)) {
			return false;
		}

		pid_t tid = __atomic_load_n(&worker->tid, __ATOMIC_SEQ_CST);
		sleeping = tid && is_sleeping(tid) ? sleeping + 1 : 0;

		sched_yield();
	}

	return true;
}

int worker_join(struct worker *worker)
{
	TEST_ASSERT_EQUAL_INT(0, pthread_join(worker->thread, NULL));

	return worker->result;
}
