/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <ocre/ipc/transport.h>

#include "../../common/local.h"
#include "../../common/supervisor.h"

#include "helper.h"
#include "log_file.h"
#include "pid_file.h"
#include "server.h"

/* Each client has a helper for as long as it is connected. Half of them can wait for containers. */
#define MAX_HELPERS	    1024

#define ACCEPT_RETRY_MS	    100
#define KILL_RETRY_MS	    50
#define SHUTDOWN_TIMEOUT_MS (OCRE_SUPERVISOR_STOP_TIMEOUT_MS + 5000)
#define HELPERS_TIMEOUT_MS  1000

static bool verbose;

static int usage(const char *argv0)
{
	fprintf(stderr, "Usage: %s [options]\n", argv0);
	fprintf(stderr, "\nStart the Ocre daemon.\n");
	fprintf(stderr, "\nOptions:\n");
	fprintf(stderr, "  -v                       Enable verbose logging\n");
	fprintf(stderr, "  -w WORKDIR               Specifies a working directory\n");
	fprintf(stderr, "  -H SOCKET_PATH           Listen on this UNIX domain socket (default: %s)\n",
		OCRE_IPC_DEFAULT_SOCKET_PATH);
	fprintf(stderr, "  -G GROUP                 The members of this group can also use the socket\n");
	fprintf(stderr, "  -P PID_FILE              Write the process ID to this file (default: none)\n");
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

static int get_group(const char *name, gid_t *gid)
{
	/* cppcheck-suppress getgrnamCalled ; there are no other threads */
	const struct group *group = getgrnam(name);

	if (!group) {
		fprintf(stderr, "There is no group '%s'\n", name);
		return -1;
	}

	*gid = group->gr_gid;

	return 0;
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

/* What the signals request */
static volatile sig_atomic_t stop_requested = 0;

static void terminate(int signum)
{
	(void)signum;

	stop_requested = 1;
}

static void child_ended(int signum)
{
	(void)signum;
}

/* These signals are blocked, except while waiting for them. Removes them from wait_mask. */
static void setup_signals(sigset_t *wait_mask)
{
	sigset_t signals;

	/* The second signal is not handled, so it is always possible to interrupt the shutdown */

	const struct sigaction terminate_action = {.sa_handler = terminate, .sa_flags = SA_RESETHAND};
	sigaction(SIGTERM, &terminate_action, NULL);
	sigaction(SIGINT, &terminate_action, NULL);

	const struct sigaction child_action = {.sa_handler = child_ended};
	sigaction(SIGCHLD, &child_action, NULL);

	sigemptyset(&signals);
	sigaddset(&signals, SIGTERM);
	sigaddset(&signals, SIGINT);
	sigaddset(&signals, SIGCHLD);
	pthread_sigmask(SIG_BLOCK, &signals, wait_mask);
	sigdelset(wait_mask, SIGTERM);
	sigdelset(wait_mask, SIGINT);
	sigdelset(wait_mask, SIGCHLD);

	/* The clients can use our terminal. Do not stop if we were started in its background. */

	signal(SIGPIPE, SIG_IGN);
	signal(SIGTTIN, SIG_IGN);
	signal(SIGTTOU, SIG_IGN);
}

/* The PIDs of the helpers. The other children are the supervisors of the containers, which
 * have lost their parent.
 */
struct helpers {
	pid_t pids[MAX_HELPERS];
	int count;
};

static void collect_children(struct helpers *helpers)
{
	pid_t pid;

	while ((pid = waitpid(-1, NULL, WNOHANG)) > 0) {
		for (int i = 0; i < helpers->count; i++) {
			if (helpers->pids[i] == pid) {
				helpers->pids[i] = helpers->pids[--helpers->count];
				break;
			}
		}
	}
}

static void start_helper(struct server *server, struct local *local, struct helpers *helpers, const sigset_t *wait_mask,
			 int client)
{
	/* Leave some for the clients that can kill the containers */

	const bool can_wait = helpers->count < MAX_HELPERS / 2;

	fflush(NULL);

	pid_t pid = fork();
	if (pid < 0) {
		perror("fork");
		return;
	}

	if (pid) {
		helpers->pids[helpers->count++] = pid;
		return;
	}

	/* A new daemon can use the directory and the socket, even if we are still waiting for a container */

	close(server->listener);
	ocre_local_unlock(local);

	/* The signals of the terminal are for the daemon, which kills the containers. Then the client still gets the
	 * result.
	 */

	setpgid(0, 0);
	signal(SIGTERM, SIG_IGN);
	signal(SIGINT, SIG_IGN);
	signal(SIGCHLD, SIG_DFL);
	pthread_sigmask(SIG_SETMASK, wait_mask, NULL);

	ocred_helper_run(local, client, can_wait, verbose);
	ocre_local_close(local);

	exit(0);
}

static void serve(struct server *server, struct local *local, struct helpers *helpers, const sigset_t *wait_mask)
{
	bool wait = false;

	while (!stop_requested) {
		const struct timespec retry = {.tv_nsec = ACCEPT_RETRY_MS * 1000000};
		struct pollfd pfd = {.fd = helpers->count < MAX_HELPERS && !wait ? server->listener : -1,
				     .events = POLLIN};

		int rc = ppoll(&pfd, 1, wait ? &retry : NULL, wait_mask);

		collect_children(helpers);
		wait = false;

		if (rc <= 0 || !pfd.revents) {
			continue;
		}

		int client = accept4(server->listener, NULL, NULL, SOCK_CLOEXEC);
		if (client >= 0) {
			start_helper(server, local, helpers, wait_mask, client);
			close(client);
		} else if (errno != EAGAIN && errno != EINTR && errno != ECONNABORTED) {
			/* Probably out of file descriptors. Avoid a busy loop. */

			perror("accept");
			wait = true;
		}
	}
}

/* The clients that are waiting still get a response */
static void stop_containers(struct local *local, struct helpers *helpers)
{
	for (int i = 0; i < SHUTDOWN_TIMEOUT_MS / KILL_RETRY_MS; i++) {
		/* A helper could be about to start one, but do not wait long for a client that sends nothing */

		if (!ocre_local_shut_down(local, false) &&
		    (!helpers->count || i >= HELPERS_TIMEOUT_MS / KILL_RETRY_MS)) {
			return;
		}

		usleep(KILL_RETRY_MS * 1000);
		collect_children(helpers);
	}

	ocre_local_shut_down(local, true);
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
	const char *group = NULL;
	gid_t gid = -1;

	struct server server = {.listener = -1};

	while ((opt = getopt(argc, argv, "+hvw:H:G:P:l:")) != -1) {
		int rc = 0;

		switch (opt) {
			case 'v':
				verbose = true;
				break;
			case 'w':
				rc = set_option(&workdir, "Working directory");
				break;
			case 'H':
				rc = set_option(&socket_path, "Control socket");
				break;
			case 'G':
				rc = set_option(&group, "Group");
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

	if (!socket_path) {
		socket_path = OCRE_IPC_DEFAULT_SOCKET_PATH;
	}

	if (ocred_server_reserve_stdio()) {
		return 1;
	}

	if (group && get_group(group, &gid)) {
		return 1;
	}

	setup_signals(&wait_mask);
	leave_terminal();

	if (log_file) {
		if (ocred_log_file_open(log_file)) {
			return 1;
		}

		sigdelset(&wait_mask, SIGHUP);
	}

	if (pid_file && ocred_pid_file_acquire(pid_file)) {
		return 1;
	}

	/* Do this before touching the working directory, as it could be in use by another daemon */

	if (ocred_server_listen(&server, socket_path, gid)) {
		goto finish_pid_file;
	}

	struct ocre_error error = {0};
	struct local *local = ocre_local_open(workdir, false, &error);
	if (!local) {
		fprintf(stderr, "%s\n", error.text);
		ocre_error_clear(&error);
		goto finish_socket;
	}

	/* The processes of the containers are started by the helpers, which do not wait for them */

	prctl(PR_SET_CHILD_SUBREAPER, 1);

	ocred_log_file_start();

	/* The first client has to wait until this is done, so it already sees them running */

	ocre_local_boot(local);

	fprintf(stderr, "Ocre daemon started, listening on '%s'\n", socket_path);

	static struct helpers helpers;

	serve(&server, local, &helpers, &wait_mask);

	fprintf(stderr, "Ocre daemon stopping\n");

	/* From now on, the signals are not handled */

	pthread_sigmask(SIG_SETMASK, &wait_mask, NULL);

	/* Before the socket is closed. After that, another daemon can already have its own one with this path, and the
	 * containers can take some seconds to stop.
	 */

	unlink(socket_path);
	close(server.listener);
	stop_containers(local, &helpers);

	ocre_local_close(local);
	ocred_pid_file_release();

	return 0;

finish_socket:
	unlink(socket_path);

finish_pid_file:
	ocred_pid_file_release();

	return ret;
}
