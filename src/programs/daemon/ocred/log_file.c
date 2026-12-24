/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "log_file.h"

static const char *log_path = NULL;
static int log_fd = -1;

static int open_file(void)
{
	return open(log_path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC | O_NOCTTY, S_IRUSR | S_IWUSR);
}

/* Everything here is also called from the signal handler, so only async-signal-safe functions are allowed */
static void redirect(int fd)
{
	dup2(fd, STDOUT_FILENO);
	dup2(fd, STDERR_FILENO);

	if (fd > STDERR_FILENO) {
		close(fd);
	}
}

static void reopen(int signum)
{
	(void)signum;

	int saved_errno = errno;

	int fd = open_file();
	if (fd >= 0) {
		redirect(fd);
	} else {
		static const char message[] = "Failed to open the log file again. Still using the old one.\n";
		ssize_t rc = write(STDERR_FILENO, message, sizeof(message) - 1);
		(void)rc;
	}

	errno = saved_errno;
}

int ocred_log_file_open(const char *path, sigset_t *wait_mask)
{
	sigset_t signals;

	log_path = path;

	log_fd = open_file();
	if (log_fd < 0) {
		fprintf(stderr, "Failed to open log file '%s': %s\n", path, strerror(errno));
		return -1;
	}

	/* The runtime engine also writes to the standard output. Keep the messages in order. */

	setvbuf(stdout, NULL, _IOLBF, 0);

	sigemptyset(&signals);
	sigaddset(&signals, SIGHUP);
	pthread_sigmask(SIG_BLOCK, &signals, wait_mask);
	sigdelset(wait_mask, SIGHUP);

	const struct sigaction action = {.sa_handler = reopen, .sa_flags = SA_RESTART};
	sigaction(SIGHUP, &action, NULL);

	return 0;
}

void ocred_log_file_start(void)
{
	if (log_fd >= 0) {
		redirect(log_fd);
		log_fd = -1;
	}
}
