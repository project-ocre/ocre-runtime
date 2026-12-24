/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "process.h"
#include "store.h"
#include "supervisor.h"

/* How often to check if we are still in charge, while waiting to start the container again */
#define CHECK_INTERVAL_MS 1000

void ocre_supervisor_set_name(char name[SUPERVISOR_NAME_SIZE])
{
	struct timespec now;

	/* A name is never used again. This also includes the ones from before the system restarted. */

	clock_gettime(CLOCK_REALTIME, &now);
	snprintf(name, SUPERVISOR_NAME_SIZE, "%d.%lld.%ld", (int)getpid(), (long long)now.tv_sec, now.tv_nsec);
}

static int64_t get_time_ms(void)
{
	struct timespec now;

	clock_gettime(CLOCK_MONOTONIC, &now);

	return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

/* Our standard streams are the ones of the command that started the container. Do not hold them. */
static int set_stdio(const struct store_entry *entry)
{
	int null_fd = open("/dev/null", O_RDWR | O_CLOEXEC);
	int log_fd = openat(entry->dir, STORE_LOG_FILE, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);

	int rc = null_fd < 0 || log_fd < 0 || dup2(null_fd, STDIN_FILENO) < 0 || dup2(null_fd, STDOUT_FILENO) < 0 ||
		 dup2(log_fd, STDERR_FILENO) < 0;

	if (null_fd > STDERR_FILENO) {
		close(null_fd);
	}

	if (log_fd > STDERR_FILENO) {
		close(log_fd);
	}

	return rc ? -1 : 0;
}

/* Returns 0 if the container has exited and we are still in charge of it */
static int wait_for_exit(const char *containers_dir, const char *id, const char *name, int *exit_status)
{
	struct store_entry entry;

	if (ocre_store_open(containers_dir, id, &entry)) {
		return -1;
	}

	/* If its process has crashed, there is nothing better than the unknown status */

	*exit_status = STORE_STATUS_UNKNOWN;

	int rc = ocre_store_wait(&entry) || !ocre_store_is_supervisor(&entry, name);
	if (!rc) {
		ocre_store_read_status(&entry, exit_status);
	}

	ocre_store_close(&entry);

	return rc ? -1 : 0;
}

static bool is_in_charge(const char *containers_dir, const char *id, const char *name)
{
	struct store_entry entry;

	if (ocre_store_open(containers_dir, id, &entry)) {
		return false;
	}

	bool in_charge = ocre_store_is_supervisor(&entry, name);

	ocre_store_close(&entry);

	return in_charge;
}

void ocre_supervisor_give_up(const char *containers_dir, const char *id, const char *name)
{
	struct store_entry entry;

	if (ocre_store_open(containers_dir, id, &entry)) {
		return;
	}

	if (ocre_store_is_supervisor(&entry, name)) {
		ocre_store_clear_supervisor(&entry);
	}

	ocre_store_close(&entry);
}

static void supervise(const char *containers_dir, const char *id, const char *name, struct restart *restart,
		      int (*start)(void *arg), void *arg)
{
	int rc = 0;

	for (;;) {
		int exit_status = STORE_STATUS_UNKNOWN;
		int64_t start_time = get_time_ms();

		if (!rc && wait_for_exit(containers_dir, id, name, &exit_status)) {
			return;
		}

		/* The processes that we started before */

		while (waitpid(-1, NULL, WNOHANG) > 0) {
		}

		if (!ocre_restart_next(restart, exit_status, get_time_ms() - start_time)) {
			break;
		}

		for (int left = restart->delay_ms; left > 0; left -= CHECK_INTERVAL_MS) {
			usleep((left < CHECK_INTERVAL_MS ? left : CHECK_INTERVAL_MS) * 1000);

			if (!is_in_charge(containers_dir, id, name)) {
				return;
			}
		}

		rc = start(arg);
		if (rc > 0) {
			return;
		}
	}

	ocre_supervisor_give_up(containers_dir, id, name);
}

int ocre_supervisor_start(const char *containers_dir, const char *id, const char *name, const struct restart *restart,
			  int (*start)(void *arg), void *arg)
{
	pid_t pid = ocre_process_fork(NULL, 0);
	if (pid) {
		return pid < 0 ? -1 : 0;
	}

	struct store_entry entry;
	struct restart state = *restart;

	/* Who started us can ignore them */

	signal(SIGTERM, SIG_DFL);
	signal(SIGINT, SIG_DFL);
	signal(SIGHUP, SIG_DFL);
	signal(SIGCHLD, SIG_DFL);

	if (ocre_store_open(containers_dir, id, &entry)) {
		/* It was already removed */

		exit(0);
	}

	int rc = set_stdio(&entry);

	ocre_store_close(&entry);

	if (!rc) {
		supervise(containers_dir, id, name, &state, start, arg);
	}

	exit(rc ? 1 : 0);
}
