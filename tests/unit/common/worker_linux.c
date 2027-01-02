/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <unity.h>

#include "worker.h"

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
static bool look(unsigned long *sum)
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

int worker_count_threads(void)
{
	int count = 0;
	char line[128];
	FILE *status = fopen("/proc/self/status", "r");

	TEST_ASSERT_NOT_NULL(status);

	while (fgets(line, sizeof(line), status)) {
		sscanf(line, "Threads: %d", &count);
	}

	fclose(status);

	return count;
}

bool worker_others_sleep(void)
{
	unsigned long before = 0, after = 0;

	/* This has to be so for all of them at the same time: between the two looks, none of them has run */

	return look(&before) && look(&after) && before == after;
}

void worker_compute(void)
{
}
