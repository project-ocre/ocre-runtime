/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <uthash/utlist.h>

#include <ocre/ocre.h>

#include "../daemon/ocred/server.h"

#include "process.h"
#include "restart.h"
#include "supervisor.h"

#define NEVER INT64_MAX

/* There is a single container for each supervisor */

static struct server server;
static struct store_entry entry;
static struct ocre_container_config config;
static const char *workdir;
static const char *container_id;

static pid_t pid;	   /* The process of the container. 0 if there is none. */
static int messages = -1;  /* From this process */
static bool requested;	   /* Somebody has requested to start the container */
static bool started;	   /* The container runs, or has run */
static bool exited;	   /* We got the exit status */
static int exit_status;	   /* Only valid if exited */
static bool stopped;	   /* The user does not want it to be running anymore */
static int64_t start_time; /* When the process was started */
static int64_t restart_time = NEVER;
static struct restart restart;

/* What was in the directory before we started the container */
static bool started_before;
static int previous_status;

static volatile sig_atomic_t terminated;

static void terminate(int signum)
{
	(void)signum;

	terminated = 1;
}

static void child_ended(int signum)
{
	(void)signum;
}

/* These signals are blocked, except while waiting for them */
static void setup_signals(sigset_t *wait_mask)
{
	sigset_t signals;
	const struct sigaction terminate_action = {.sa_handler = terminate};
	const struct sigaction child_action = {.sa_handler = child_ended};

	sigaction(SIGTERM, &terminate_action, NULL);
	sigaction(SIGINT, &terminate_action, NULL);
	sigaction(SIGCHLD, &child_action, NULL);

	sigemptyset(&signals);
	sigaddset(&signals, SIGTERM);
	sigaddset(&signals, SIGINT);
	sigaddset(&signals, SIGCHLD);
	sigprocmask(SIG_BLOCK, &signals, wait_mask);
	sigdelset(wait_mask, SIGTERM);
	sigdelset(wait_mask, SIGINT);
	sigdelset(wait_mask, SIGCHLD);

	signal(SIGPIPE, SIG_IGN);
	signal(SIGHUP, SIG_IGN);
}

/* The container did not run, so nothing has changed */
static void restore_status(void)
{
	if (started_before) {
		ocre_store_write_status(&entry, previous_status);
	} else {
		ocre_store_clear_status(&entry);
	}
}

/* Start the process of the container. Without the files of a client, it has no input, and its output goes to the log.
 */
static int start_process(const int *fds, const bool *explicit_stdio)
{
	int ret = -1;
	int null_fd = open("/dev/null", O_RDWR | O_CLOEXEC);
	int log_fd = openat(entry.dir, STORE_LOG_FILE, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
	struct process_params params = {
		.workdir = workdir,
		.id = container_id,
		.config = &config,
		.stdio = {null_fd, log_fd, log_fd},
		.log = log_fd,
	};

	if (null_fd < 0 || log_fd < 0) {
		perror("Failed to prepare the output of the container");
		goto finish;
	}

	/* A detached container should not hold the terminal or the pipes of who started it, unless told otherwise */

	for (int i = 0; fds && i < OCRE_IPC_STDIO_COUNT; i++) {
		if (!config.detached || explicit_stdio[i]) {
			params.stdio[i] = fds[i];
		}
	}

	/* This is the result if we crash, or if the system restarts */

	if (ocre_store_write_status(&entry, STORE_STATUS_UNKNOWN)) {
		goto finish;
	}

	started = false;
	exited = false;
	start_time = ocred_server_now();
	restart_time = NEVER;

	pid = ocre_process_start(&params, &messages);
	if (pid < 0) {
		pid = 0;
		restore_status();
		goto finish;
	}

	ret = 0;

finish:
	if (null_fd >= 0) {
		close(null_fd);
	}

	if (log_fd >= 0) {
		close(log_fd);
	}

	return ret;
}

/* From now on, the container does not start again until the user starts it */
static void stop(void)
{
	stopped = true;
	restart_time = NEVER;
	ocre_store_set_restart(&entry, false);

	if (pid) {
		kill(pid, SIGKILL);
	}
}

static bool is_waiting(const struct client *client, uint32_t command)
{
	return client->state == CLIENT_WAITING && client->command == command;
}

/* Tell the clients that are waiting for this */
static void respond_waiting(uint32_t command, enum ocre_ipc_error error, int32_t result)
{
	struct client *client;

	LL_FOREACH(server.clients, client)
	{
		if (is_waiting(client, command)) {
			ocred_server_respond_result(client, command, error, result);
		}
	}
}

static void container_started(void)
{
	started = true;

	/* The process does not need the files of who started it anymore, unless the container uses them. So neither do
	 * we: our messages now go to the log.
	 */

	int log_fd = openat(entry.dir, STORE_LOG_FILE, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
	if (log_fd >= 0) {
		dup2(log_fd, STDOUT_FILENO);
		dup2(log_fd, STDERR_FILENO);
		close(log_fd);
	}

	if (config.detached) {
		respond_waiting(OCRE_IPC_CONTAINER_START, OCRE_IPC_OK, 0);
	}
}

static void receive_messages(void)
{
	struct process_message message;

	/* They are smaller than PIPE_BUF, so there is never a part of one */

	while (messages >= 0) {
		ssize_t len = read(messages, &message, sizeof(message));
		if (len < 0) {
			return;
		}

		if (len != sizeof(message)) {
			close(messages);
			messages = -1;
		} else if (message.type == PROCESS_STARTED) {
			container_started();
		} else {
			exited = true;
			exit_status = message.exit_status;
		}
	}
}

/* Save the result, before anybody is told about it */
static void save_status(int status)
{
	if (!exited) {
		/* The process did not say it. A signal has the same number in the system and in the exit status. */

		exit_status = OCRE_W_EXITCODE(0, WIFSIGNALED(status) ? WTERMSIG(status) : OCRE_SIGNAL_ABORT);
	}

	if (started) {
		ocre_store_write_status(&entry, exit_status);
		started_before = true;
		previous_status = exit_status;
	} else {
		restore_status();
	}
}

/* We are about to end. The next clients wait until then, and find the result in the files. */
static void finish(void)
{
	close(server.listener);
	server.listener = -1;
	unlinkat(entry.dir, STORE_CONTROL_FILE, 0);

	if (config.auto_remove) {
		char *containers_dir = ocre_store_path(workdir, "containers");

		if (containers_dir) {
			ocre_store_remove(containers_dir, container_id);
		}

		free(containers_dir);
	}
}

static void process_ended(int status)
{
	const int64_t run_ms = ocred_server_now() - start_time;

	receive_messages();

	if (messages >= 0) {
		close(messages);
		messages = -1;
	}

	pid = 0;

	/* It was killed while it was starting. This is not a failure to start. */

	started = started || stopped;

	save_status(status);

	/* If it cannot be started, there is only another try if it has already run */

	if (!stopped && !terminated && started_before &&
	    ocre_restart_next(&restart, started ? exit_status : -1, run_ms)) {
		restart_time = ocred_server_now() + restart.delay_ms;
	} else {
		if (!terminated) {
			ocre_store_set_restart(&entry, false);
		}

		finish();
	}

	respond_waiting(OCRE_IPC_CONTAINER_START, OCRE_IPC_OK, started ? 0 : -1);
	respond_waiting(OCRE_IPC_CONTAINER_WAIT, started ? OCRE_IPC_OK : OCRE_IPC_ERROR_FAILED, exit_status);
}

static void handle_start(struct client *client, const struct ocre_ipc_request *request)
{
	if (client->fd_count != OCRE_IPC_STDIO_COUNT) {
		fprintf(stderr, "Expected %d file descriptors, but got %zu\n", OCRE_IPC_STDIO_COUNT, client->fd_count);
		ocred_server_respond_result(client, request->command, OCRE_IPC_ERROR_MALFORMED, 0);
		return;
	}

	if (pid) {
		ocred_server_respond_result(client, request->command, OCRE_IPC_OK, -1);
		return;
	}

	requested = true;

	/* The log has the output since this moment */

	unlinkat(entry.dir, STORE_LOG_FILE, 0);

	stopped = false;

	if (ocre_restart_parse(config.restart, &restart) || start_process(client->fds, request->explicit_stdio)) {
		ocred_server_respond_result(client, request->command, OCRE_IPC_OK, -1);
		return;
	}

	ocre_store_set_restart(&entry, restart.policy != RESTART_NO);

	client->state = CLIENT_WAITING;
}

static void handle_wait(struct client *client)
{
	if (pid) {
		client->state = CLIENT_WAITING;
	} else {
		ocred_server_respond_result(client, client->command,
					    started_before ? OCRE_IPC_OK : OCRE_IPC_ERROR_FAILED, previous_status);
	}
}

static int32_t handle_kill(void)
{
	if (!pid && restart_time == NEVER) {
		return -1;
	}

	stop();

	return 0;
}

static int32_t handle_remove(void)
{
	if (pid) {
		return -1;
	}

	stop();
	config.auto_remove = true;
	finish();

	return 0;
}

static ocre_container_status_t get_status(void)
{
	if (pid) {
		return OCRE_CONTAINER_STATUS_RUNNING;
	}

	return started_before ? OCRE_CONTAINER_STATUS_STOPPED : OCRE_CONTAINER_STATUS_CREATED;
}

static void handle_request(struct client *client, const struct ocre_ipc_request *request)
{
	struct ocre_ipc_response response = {.command = request->command};

	switch (request->command) {
		case OCRE_IPC_CONTAINER_START:
			handle_start(client, request);
			return;
		case OCRE_IPC_CONTAINER_WAIT:
			handle_wait(client);
			return;
		case OCRE_IPC_GET_CONTAINER:
			break;
		case OCRE_IPC_REMOVE_CONTAINER:
			response.result = handle_remove();
			break;
		case OCRE_IPC_CONTAINER_GET_STATUS:
			response.result = get_status();
			break;
		case OCRE_IPC_CONTAINER_GET_IMAGE:
			response.string = config.image;
			break;
		case OCRE_IPC_CONTAINER_IS_DETACHED:
			response.result = config.detached;
			break;
		case OCRE_IPC_CONTAINER_KILL:
			response.result = handle_kill();
			break;
		case OCRE_IPC_CONTAINER_STOP:
		case OCRE_IPC_CONTAINER_PAUSE:
		case OCRE_IPC_CONTAINER_UNPAUSE:
			/* The runtime engine does not support these yet */

			response.result = -1;
			break;
		default:
			response.error = OCRE_IPC_ERROR_COMMAND;
			break;
	}

	ocred_server_respond(client, &response);
}

static void handle_disconnected(const struct client *client)
{
	/* Who has started a container that is not detached does not want it anymore */

	if (client->command == OCRE_IPC_CONTAINER_START && !config.detached) {
		stop();
	}
}

/* Returns true if there is still something to do */
static bool step(void)
{
	int status;

	if (terminated && pid) {
		kill(pid, SIGKILL);
	}

	receive_messages();

	if (pid && waitpid(pid, &status, WNOHANG) == pid) {
		process_ended(status);
	}

	if (!pid && !terminated && ocred_server_now() >= restart_time && start_process(NULL, NULL)) {
		/* This is also a failure, so try again later */

		restart_time = ocre_restart_next(&restart, -1, 0) ? ocred_server_now() + restart.delay_ms : NEVER;
	}

	/* The first client did not start the container yet, or is gone */

	const bool starting = server.clients && !requested;

	return pid || (!terminated && (restart_time != NEVER || starting));
}

static int run(int client)
{
	char control[64];
	sigset_t wait_mask;

	setup_signals(&wait_mask);

	server = (struct server){
		.wait_mask = &wait_mask,
		.request = handle_request,
		.disconnected = handle_disconnected,
		.listener = -1,
	};

	/* The path of a socket can only have 107 characters, and the one of the working directory can be longer */

	snprintf(control, sizeof(control), "/proc/self/fd/%d/" STORE_CONTROL_FILE, entry.dir);

	started_before = !ocre_store_read_status(&entry, &previous_status);

	if (ocre_store_read_config(&entry, &config) || ocred_server_listen(&server, control) ||
	    ocred_server_add_client(&server, client)) {
		return 1;
	}

	if (write(client, "", 1) != 1) {
		perror("write");
	}

	while (step()) {
		ocred_server_process(&server, messages, restart_time);
	}

	if (server.listener >= 0) {
		finish();
	}

	ocred_server_drain(&server);
	ocre_container_config_clear(&config);

	return 0;
}

int ocre_supervisor_start(const char *absolute_workdir, const char *id, const struct store_entry *locked_entry,
			  int client)
{
	const int keep[] = {locked_entry->dir, locked_entry->config, client};

	pid_t child = ocre_process_fork(keep, sizeof(keep) / sizeof(keep[0]));
	if (child) {
		return child < 0 ? -1 : 0;
	}

	entry = *locked_entry;
	workdir = absolute_workdir;
	container_id = id;

	exit(run(client));
}
