/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* What the tests of the daemon and of daemonless need from the supervisor of a container. WORKDIR has the path of the
 * working directory, and POLL_COUNT and POLL_INTERVAL_US how long to wait.
 */

#ifndef OCRE_TEST_SUPERVISOR_H
#define OCRE_TEST_SUPERVISOR_H

#include <dirent.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <unity.h>

/* Connect to the control socket of a container */
static int connect_control(const char *id)
{
	struct sockaddr_un address = {.sun_family = AF_UNIX};

	int len = snprintf(address.sun_path, sizeof(address.sun_path), WORKDIR "/containers/%s/ctl", id);
	TEST_ASSERT_LESS_THAN_INT(sizeof(address.sun_path), len);

	int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, s);
	TEST_ASSERT_EQUAL_INT(0, connect(s, (const struct sockaddr *)&address, sizeof(address)));

	return s;
}

/* Get the PID of the supervisor of the container, which owns the control socket */
static pid_t get_supervisor(const char *id)
{
	struct ucred peer;
	socklen_t len = sizeof(peer);
	int s = connect_control(id);

	TEST_ASSERT_EQUAL_INT(0, getsockopt(s, SOL_SOCKET, SO_PEERCRED, &peer, &len));
	TEST_ASSERT_GREATER_THAN_INT(1, peer.pid);
	close(s);

	return peer.pid;
}

/* The open files of a process. Negative if it is gone. */
static int count_open_files(pid_t pid)
{
	char path[64];
	int count = 0;

	snprintf(path, sizeof(path), "/proc/%d/fd", (int)pid);

	DIR *dir = opendir(path);
	if (!dir) {
		return -1;
	}

	while (readdir(dir)) {
		count++;
	}

	closedir(dir);

	return count;
}

/* Get the state of a process, such as 'S' if it sleeps, and its parent. Returns false if it is gone. */
static bool read_process(pid_t pid, char *state, pid_t *parent)
{
	char path[64];

	snprintf(path, sizeof(path), "/proc/%d/stat", (int)pid);

	FILE *f = fopen(path, "r");
	if (!f) {
		return false;
	}

	const int count = fscanf(f, "%*d (%*[^)]) %c %d", state, parent);

	fclose(f);

	return count == 2;
}

static bool is_asleep(pid_t pid)
{
	char state;
	pid_t parent;

	return read_process(pid, &state, &parent) && state == 'S';
}

/* Tell if a process is the test, or was started by it. Another test can run in the same build directory. */
static bool belongs_to(pid_t pid, pid_t test)
{
	char state;

	while (pid > 1 && pid != test) {
		if (!read_process(pid, &state, &pid)) {
			return false;
		}
	}

	return pid == test;
}

/* If all the other programs of this test sleep, then each of them has sent its request. If the supervisor sleeps after
 * this, it has these requests, and there is nothing left to do.
 */
static bool is_idle(pid_t supervisor)
{
	static pid_t test; /* Also in a process that it has forked */
	char build[256];
	bool idle = true;
	const struct dirent *entry;

	test = test ? test : getpid();

	const ssize_t len = readlink("/proc/self/exe", build, sizeof(build) - 1);
	TEST_ASSERT_GREATER_THAN_INT(0, len);
	build[len] = '\0';
	*(strrchr(build, '/') + 1) = '\0';

	DIR *dir = opendir("/proc");
	TEST_ASSERT_NOT_NULL(dir);

	while (idle && (entry = readdir(dir))) {
		char path[64];
		char program[256] = {0};
		const pid_t pid = atoi(entry->d_name);

		snprintf(path, sizeof(path), "/proc/%.16s/exe", entry->d_name);

		if (pid > 0 && pid != getpid() && readlink(path, program, sizeof(program) - 1) > 0 &&
		    !strncmp(program, build, strlen(build)) && belongs_to(pid, test)) {
			idle = is_asleep(pid);
		}
	}

	closedir(dir);

	return idle && is_asleep(supervisor);
}

static bool wait_until_idle(pid_t supervisor, int files)
{
	for (int i = 0; i < POLL_COUNT; i++) {
		/* First this one: the supervisor has to know the client before we look if everything is done */

		if (count_open_files(supervisor) >= files && is_idle(supervisor)) {
			return true;
		}

		usleep(POLL_INTERVAL_US);
	}

	return false;
}

/* Create a process that does something as soon as another client waits for the container. The clients that are there
 * when this is called do not count. Returns 0 in the new process, as fork() does. It has to end with _exit().
 */
static pid_t fork_until_client_waits(const char *id)
{
	const pid_t supervisor = get_supervisor(id);

	TEST_ASSERT_TRUE(wait_until_idle(supervisor, 0));

	const int files = count_open_files(supervisor);
	const pid_t pid = fork();

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, pid);

	if (!pid && !wait_until_idle(supervisor, files + 1)) {
		fprintf(stderr, "Nobody waits for '%s'\n", id);
		_exit(1);
	}

	return pid;
}

#endif /* OCRE_TEST_SUPERVISOR_H */
