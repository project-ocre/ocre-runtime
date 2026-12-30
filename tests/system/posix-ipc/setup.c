/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <signal.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/ipc/transport.h>
#include <ocre/platform/local.h>

#include "../remove_all.h"
#include "../shared_heap.h"

#include "daemon.h"

#define POLL_INTERVAL_US 20000
#define POLL_COUNT	 500 /* 10 seconds */

extern char **environ;

/* The tests are compiled with setUp and tearDown renamed to these */
extern void test_setUp(void);
extern void test_tearDown(void);

pid_t daemon_pid = -1;
char daemon_socket[64];
char daemon_pid_file[64];
const char *daemon_log_file;
bool daemon_verbose;

pid_t daemon_spawn(const char *socket_path, const char *pid_file)
{
	pid_t pid;
	int argc = 5;
	char *argv[9] = {OCRED_PATH, "-H", (char *)socket_path, "-P", (char *)pid_file};

	if (daemon_log_file) {
		argv[argc++] = "-l";
		argv[argc++] = (char *)daemon_log_file;
	}

	if (daemon_verbose) {
		argv[argc++] = "-v";
	}

	int rc = posix_spawn(&pid, OCRED_PATH, NULL, NULL, argv, environ);
	if (rc) {
		fprintf(stderr, "Failed to start the daemon: %s\n", strerror(rc));
		exit(1);
	}

	return pid;
}

void daemon_start(void)
{
	daemon_pid = daemon_spawn(daemon_socket, daemon_pid_file);

	for (int i = 0; i < POLL_COUNT; i++) {
		int s = ocre_platform_local_connect(daemon_socket);
		if (s >= 0) {
			close(s);
			return;
		}

		if (waitpid(daemon_pid, NULL, WNOHANG)) {
			break;
		}

		usleep(POLL_INTERVAL_US);
	}

	fprintf(stderr, "The daemon is not running\n");
	exit(1);
}

/* If a test or its tearDown() failed, the daemon can still be there. It must not serve the next test, or outlive us. */
static void kill_leftover_daemon(void)
{
	if (daemon_pid > 0 && waitpid(daemon_pid, NULL, WNOHANG) == 0) {
		kill(daemon_pid, SIGKILL);
		waitpid(daemon_pid, NULL, 0);
	}

	daemon_pid = -1;

	unlink(daemon_socket);
	unlink(daemon_pid_file);
}

int daemon_wait(pid_t pid)
{
	int status;

	for (int i = 0; i < POLL_COUNT; i++) {
		pid_t rc = waitpid(pid, &status, WNOHANG);
		if (rc < 0 && errno != EINTR) {
			return -1;
		}

		if (rc > 0) {
			return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
		}

		usleep(POLL_INTERVAL_US);
	}

	kill(pid, SIGKILL);
	waitpid(pid, NULL, 0);

	return -1;
}

void setUp(void)
{
	/* Do not interfere with other daemons in this host */

	snprintf(daemon_socket, sizeof(daemon_socket), "/tmp/ocre-test-%d.sock", (int)getpid());
	snprintf(daemon_pid_file, sizeof(daemon_pid_file), "/tmp/ocre-test-%d.pid", (int)getpid());
	setenv("OCRE_SOCKET", daemon_socket, 1);

	static bool registered = false;
	if (!registered) {
		atexit(kill_leftover_daemon);
		registered = true;
	}

	daemon_log_file = NULL;
	daemon_verbose = false;

	kill_leftover_daemon();
	daemon_start();

	/* In case the previous run was interrupted */

	remove_all_containers();

	test_setUp();
}

void tearDown(void)
{
	test_tearDown();

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, remove_all_containers(), "Failed to remove the containers");

	/* The daemon must survive all the tests, and terminate cleanly. If it was built with the address sanitizer,
	 * this also fails if it leaks.
	 */

	kill(daemon_pid, SIGTERM);
	remove_shared_heap("./src/ocre/var/lib/ocre");
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, daemon_wait(daemon_pid), "The daemon did not exit cleanly");
	TEST_ASSERT_LESS_THAN_INT_MESSAGE(0, access(daemon_socket, F_OK), "The daemon did not remove its socket");
	TEST_ASSERT_LESS_THAN_INT_MESSAGE(0, access(daemon_pid_file, F_OK), "The daemon did not remove its PID file");
}
