/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The daemon for NuttX. It starts the server that it has in common with Zephyr.
 */

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <ocre/ocre.h>
#include <ocre/platform/config.h>

#include "../monolithic/remote.h"
#include "../monolithic/server.h"

static void terminate(int signum)
{
	(void)signum;

	ocred_server_stop();
}

void ocred_interrupt_thread(pthread_t thread)
{
	/* The runtime engine uses this signal in the same way for the threads of the containers, so it has a handler */

	pthread_kill(thread, SIGUSR1);
}

int ocred_create_thread(pthread_t *thread, void *(*run)(void *arg), void *arg)
{
	pthread_attr_t attr;
	sigset_t signals, old_signals;

	/* The signals are for the main thread. This thread also creates the ones of the containers. */

	sigemptyset(&signals);
	sigaddset(&signals, SIGTERM);
	sigaddset(&signals, SIGINT);

	pthread_attr_init(&attr);
	pthread_attr_setstacksize(&attr, CONFIG_OCRE_COMMAND_STACK_SIZE);

	/* CONFIG_SYSTEM_OCRE_DAEMON_PRIORITY is for all the threads of ocred. The containers get a lower one. */

	pthread_attr_setinheritsched(&attr, PTHREAD_INHERIT_SCHED);
	pthread_sigmask(SIG_BLOCK, &signals, &old_signals);

	const int rc = pthread_create(thread, &attr, run, arg);

	pthread_sigmask(SIG_SETMASK, &old_signals, NULL);
	pthread_attr_destroy(&attr);

	return rc;
}

static int run(const char *workdir)
{
	int ret = -1;
	const struct sigaction action = {.sa_handler = terminate};

	sigaction(SIGTERM, &action, NULL);
	sigaction(SIGINT, &action, NULL);
	signal(SIGPIPE, SIG_IGN);

	if (ocre_initialize(NULL)) {
		goto finish_signals;
	}

	struct ocre_error error;
	struct ocre_context *context = ocre_create_context(workdir, &error);

	if (!context) {
		fprintf(stderr, "Failed to create Ocre context: %s\n", error.text);
		ocre_error_clear(&error);
		goto finish;
	}

	fprintf(stderr, "Ocre daemon started, listening on '%s'\n", CONFIG_OCRE_SOCKET_PATH);

#ifdef CONFIG_OCRE_REMOTE
	ocred_remote_start(CONFIG_OCRE_SOCKET_PATH);
#endif

	ocred_server_run(context);

	fprintf(stderr, "Ocre daemon stopping\n");

	ocred_server_finish();

	/* The containers that are kept are there again the next time */

	ret = ocre_destroy_context(context);

finish:
	ocre_deinitialize();

finish_signals:
	/* The server is closed after this */

	signal(SIGTERM, SIG_IGN);
	signal(SIGINT, SIG_IGN);

	return ret;
}

static int usage(const char *argv0)
{
	fprintf(stderr, "Usage: %s [options]\n", argv0);
	fprintf(stderr, "\nStart the Ocre daemon, which runs the containers of the 'ocre' command.\n");
	fprintf(stderr, "\nOptions:\n");
	fprintf(stderr, "  -w WORKDIR  Specifies a working directory (default: %s)\n",
		CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY);
	fprintf(stderr, "  -h          Display this help message\n");

	return EXIT_FAILURE;
}

int main(int argc, char *argv[])
{
	int opt;
	const char *workdir = NULL;

	while ((opt = getopt(argc, argv, "hw:")) != -1) {
		if (opt == 'h') {
			usage(argv[0]);
			return EXIT_SUCCESS;
		}

		if (opt != 'w') {
			return usage(argv[0]);
		}

		workdir = optarg;
	}

	if (optind < argc) {
		fprintf(stderr, "Unexpected argument '%s'\n\n", argv[optind]);
		return usage(argv[0]);
	}

	/* A container that is not detached must not get what is typed in the terminal */

	const int null_fd = open("/dev/null", O_RDONLY);
	if (null_fd < 0 || dup2(null_fd, STDIN_FILENO) < 0) {
		perror("/dev/null");
		return EXIT_FAILURE;
	}

	if (null_fd != STDIN_FILENO) {
		close(null_fd);
	}

	if (ocred_server_open(CONFIG_OCRE_SOCKET_PATH)) {
		fprintf(stderr, "Failed to listen on '%s': %s\n", CONFIG_OCRE_SOCKET_PATH,
			errno == EADDRINUSE ? "ocred is already running" : strerror(errno));
		return EXIT_FAILURE;
	}

	const int rc = run(workdir);

	ocred_server_close();

#ifdef CONFIG_OCRE_REMOTE
	ocred_remote_stop();
#endif

	return rc ? EXIT_FAILURE : EXIT_SUCCESS;
}
