/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <dirent.h>
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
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

/* Returns false if there is no such thread */
static bool read_file(pid_t tid, const char *name, char *data, size_t size)
{
	char path[64];

	snprintf(path, sizeof(path), "/proc/self/task/%d/%s", (int)tid, name);

	int fd = open(path, O_RDONLY);
	if (fd < 0) {
		return false;
	}

	ssize_t len = read(fd, data, size - 1);
	close(fd);

	if (len <= 0) {
		return false;
	}

	data[len] = '\0';

	return true;
}

/* Look at all the threads, except this one. Returns false if one of them runs or could run, or if it only waits until
 * somebody reads our output. Adds something to the sum that is different if one of them has run in the meantime.
 */
static bool all_sleep(unsigned long *sum)
{
	bool ret = true;
	struct dirent *entry;

	DIR *dir = opendir("/proc/self/task");
	TEST_ASSERT_NOT_NULL(dir);

	while ((entry = readdir(dir))) {
		char data[4096];
		unsigned long number, fd;
		const pid_t tid = atoi(entry->d_name);

		if (tid == 0 || tid == (pid_t)syscall(SYS_gettid)) {
			continue;
		}

		/* If it cannot be read, the thread has just ended */

		const char *state = read_file(tid, "status", data, sizeof(data)) ? strstr(data, "\nState:\t") : NULL;
		const char *switches = state ? strstr(state, "\nvoluntary_ctxt_switches:") : NULL;

		if (!switches || state[8] != 'S') {
			ret = false;
			break;
		}

		*sum += tid + strtoul(strchr(switches, ':') + 1, NULL, 10);

		/* The number of the system call and its first argument */

		if (read_file(tid, "syscall", data, sizeof(data)) && sscanf(data, "%lu %lx", &number, &fd) == 2 &&
		    (number == SYS_write || number == SYS_writev) && (fd == STDOUT_FILENO || fd == STDERR_FILENO)) {
			ret = false;
			break;
		}
	}

	closedir(dir);

	return ret;
}

bool worker_wait_blocked(struct worker *worker)
{
	/* The thread could only wait for a lock that another one has. So nobody else can be able to run, and this has
	 * to be so for all of them at the same time: between the two looks, none of them has run.
	 */

	for (;;) {
		unsigned long before = 0, after = 0;

		if (__atomic_load_n(&worker->finished, __ATOMIC_SEQ_CST)) {
			return false;
		}

		if (__atomic_load_n(&worker->tid, __ATOMIC_SEQ_CST) && all_sleep(&before) && all_sleep(&after) &&
		    before == after) {
			return !__atomic_load_n(&worker->finished, __ATOMIC_SEQ_CST);
		}

		sched_yield();
	}
}

int worker_join(struct worker *worker)
{
	TEST_ASSERT_EQUAL_INT(0, pthread_join(worker->thread, NULL));

	return worker->result;
}
