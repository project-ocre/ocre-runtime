/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <ocre/ocre.h>
#include <ocre/ipc/transport.h>

#include "log_file.h"
#include "pid_file.h"
#include "server.h"

#define DEFAULT_PID_FILE "ocre.pid"

static void terminate(int signum)
{
	(void)signum;

	ocred_server_stop();
}

static int usage(const char *argv0)
{
	fprintf(stderr, "Usage: %s [options]\n", argv0);
	fprintf(stderr, "\nStart the Ocre daemon.\n");
	fprintf(stderr, "\nOptions:\n");
	fprintf(stderr, "  -v                       Enable verbose logging\n");
	fprintf(stderr, "  -w WORKDIR               Specifies a working directory\n");
	fprintf(stderr, "  -H SOCKET_PATH           Listen on this UNIX domain socket (default: %s)\n",
		OCRE_IPC_DEFAULT_SOCKET_PATH);
	fprintf(stderr, "  -P PID_FILE              Use a PID file (default: %s)\n", DEFAULT_PID_FILE);
	fprintf(stderr, "  -l LOG_FILE              Append the messages of the daemon to this file\n");
	fprintf(stderr, "  -h                       Display this help message\n");

	return 1;
}

/* Set an option that takes an argument and can be supplied only once */
static int set_option(const char **option, const char *name)
{
	if (*option) {
		fprintf(stderr, "%s can be set only once\n\n", name);
		return -1;
	}

	if (optarg[0] == '\0') {
		fprintf(stderr, "%s cannot be empty\n\n", name);
		return -1;
	}

	*option = optarg;

	return 0;
}

/* If the standard streams are closed, the next files that we open would take their place, and get our messages and the
 * output of the containers.
 */
static int reserve_stdio(void)
{
	int fd;

	do {
		fd = open("/dev/null", O_RDWR);
		if (fd < 0) {
			return -1;
		}
	} while (fd <= STDERR_FILENO);

	return close(fd);
}

/* The containers can use the terminal of the clients. If it is also our controlling terminal, and we are in the
 * background, we are not allowed to read from it.
 */
static void leave_terminal(void)
{
	/* If we lead the session, this would terminate it. But then no client can share our terminal. */

	if (getsid(0) == getpid()) {
		return;
	}

	int fd = open("/dev/tty", O_RDWR | O_CLOEXEC);
	if (fd >= 0) {
		ioctl(fd, TIOCNOTTY);
		close(fd);
	}
}

static void setup_signals(void)
{
	/* The second signal is not handled, so it is always possible to interrupt the shutdown */

	struct sigaction action = {
		.sa_handler = terminate,
		.sa_flags = SA_RESETHAND,
	};

	sigaction(SIGTERM, &action, NULL);
	sigaction(SIGINT, &action, NULL);

	/* The clients, and the pipes they give to the containers, can be closed at any time */

	signal(SIGPIPE, SIG_IGN);

	/* The containers can use the terminal of the clients. Do not stop the daemon if it was started in the
	 * background of the same terminal.
	 */

	signal(SIGTTIN, SIG_IGN);
	signal(SIGTTOU, SIG_IGN);
}

int main(int argc, char *argv[])
{
	int ret = 1;
	int opt;
	const char *workdir = NULL;
	const char *pid_file = NULL;
	const char *log_file = NULL;
	sigset_t wait_mask;
	const char *socket_path = NULL;

	struct server server = {
		.listener = -1,
		.mutex = PTHREAD_MUTEX_INITIALIZER,
		.wake = {-1, -1},
	};

	while ((opt = getopt(argc, argv, "+hvw:H:P:l:")) != -1) {
		int rc = 0;

		switch (opt) {
			case 'v':
				server.verbose = true;
				break;
			case 'w':
				rc = set_option(&workdir, "Working directory");
				break;
			case 'H':
				rc = set_option(&socket_path, "Control socket");
				break;
			case 'P':
				rc = set_option(&pid_file, "PID file");
				break;
			case 'l':
				rc = set_option(&log_file, "Log file");
				break;
			case 'h':
				usage(argv[0]);
				return 0;
			default:
				rc = -1;
				break;
		}

		if (rc) {
			return usage(argv[0]);
		}
	}

	if (optind < argc) {
		fprintf(stderr, "Unexpected argument '%s'\n\n", argv[optind]);
		return usage(argv[0]);
	}

	if (!pid_file) {
		pid_file = DEFAULT_PID_FILE;
	}

	if (!socket_path) {
		socket_path = OCRE_IPC_DEFAULT_SOCKET_PATH;
	}

	if (reserve_stdio()) {
		return 1;
	}

	setup_signals();
	leave_terminal();

	if (log_file) {
		if (ocred_log_file_open(log_file, &wait_mask)) {
			return 1;
		}

		server.wait_mask = &wait_mask;
	}

	if (ocred_pid_file_acquire(pid_file)) {
		return 1;
	}

	if (pipe2(server.wake, O_CLOEXEC | O_NONBLOCK)) {
		perror("pipe2");
		goto finish_pid_file;
	}

	/* Do this before touching the working directory, as it could be in use by another daemon */

	if (ocred_server_listen(&server, socket_path)) {
		goto finish_pipe;
	}

	if (ocre_initialize(NULL)) {
		fprintf(stderr, "Failed to initialize runtimes\n");
		goto finish_socket;
	}

	server.context = ocre_create_context(workdir);
	if (!server.context) {
		fprintf(stderr, "Failed to create ocre context\n");
		goto finish_ocre;
	}

	ocred_log_file_start();

	fprintf(stderr, "Ocre daemon started, listening on '%s'\n", socket_path);

	ocred_server_run(&server);

	fprintf(stderr, "Ocre daemon stopping\n");

	if (ocred_containers_running(&server)) {
		/* It is not possible to free the resources in use by the containers. Leave it to the operating system.
		 */

		fprintf(stderr, "Some containers did not exit\n");
		unlink(socket_path);
		ocred_pid_file_release();
		_exit(1);
	}

	while (server.containers) {
		if (ocred_container_remove(&server, server.containers)) {
			fprintf(stderr, "Failed to remove container\n");
			break;
		}
	}

	ret = 0;

	ocre_destroy_context(server.context);

finish_ocre:
	ocre_deinitialize();

finish_socket:
	unlink(socket_path);
	close(server.listener);

finish_pipe:
	close(server.wake[0]);
	close(server.wake[1]);

finish_pid_file:
	ocred_pid_file_release();

	return ret;
}
