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

#include "../../ocre/restart.h"
#include "../daemon/ocred/server.h"

#include "output.h"
#include "process.h"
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
static int wait_status;	   /* How this process ended */
static bool running;	   /* Until the process has ended, and all its output is copied */
static bool requested;	   /* Somebody has requested to start the container */
static bool started;	   /* The container runs, or has run */
static bool exited;	   /* We got the exit status */
static int exit_status;	   /* Only valid if exited */
static bool stopped;	   /* The user does not want it to be running anymore */
static bool paused;	   /* The process is suspended */
static int64_t start_time; /* When the process was started */
static int64_t restart_time = NEVER;
static int64_t kill_time = NEVER; /* When to kill the container, because the supervisor has to end */
static bool ending;		  /* The container was already told that the supervisor has to end */
static struct restart restart;
static struct ocre_output *output;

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

/* The container did not run, so its status is the one of the last time. Its log is already the one of this try, as on
 * the other systems.
 */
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
	int targets[2] = {OCRE_OUTPUT_LOG_ONLY, OCRE_OUTPUT_LOG_ONLY};
	int ends[2] = {-1, -1};
	int input_fd = -1;
	int null_fd = open("/dev/null", O_RDWR | O_CLOEXEC);
	struct process_params params = {
		.workdir = workdir,
		.id = container_id,
		.config = &config,
		.stdio = {null_fd},
		.messages = ocre_output_get_messages_fd(output),
		.started_by_user = fds != NULL,
	};

	if (null_fd < 0) {
		perror("/dev/null");
		goto finish;
	}

	/* A detached container should not hold the terminal or the pipes of who started it, unless told otherwise. What
	 * was explicitly set is used directly.
	 */

	if (fds && (!config.detached || explicit_stdio[STDIN_FILENO])) {
		params.stdio[STDIN_FILENO] = fds[STDIN_FILENO];
	} else if (config.interactive) {
		input_fd = ocre_output_start_input(output);
		if (input_fd < 0) {
			goto finish;
		}

		params.stdio[STDIN_FILENO] = input_fd;
	}

	for (int i = 0; fds && i < 2; i++) {
		if (explicit_stdio[STDOUT_FILENO + i]) {
			targets[i] = OCRE_OUTPUT_IGNORED;
			params.stdio[STDOUT_FILENO + i] = fds[STDOUT_FILENO + i];
		} else if (!config.detached) {
			targets[i] = fds[STDOUT_FILENO + i];
		}
	}

	if (ocre_output_start(output, targets, ends)) {
		goto finish;
	}

	for (int i = 0; i < 2; i++) {
		if (ends[i] >= 0) {
			params.stdio[STDOUT_FILENO + i] = ends[i];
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

	running = true;
	ret = 0;

finish:
	for (int i = 0; i < 2; i++) {
		if (ends[i] >= 0) {
			close(ends[i]);
		}
	}

	if (ret) {
		/* Nobody has the other ends, so this closes ours */

		ocre_output_process(output);
	}

	if (input_fd >= 0) {
		close(input_fd);
	}

	if (null_fd >= 0) {
		close(null_fd);
	}

	return ret;
}

/* From now on, the container does not start again until the user starts it */
static void stop(void)
{
	stopped = true;
	restart_time = NEVER;
	ocre_store_set_restart(&entry, false);

	/* The user does not want to wait for a slow reader anymore either */

	ocre_output_do_not_wait(output);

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

/* From now on, our messages do not go to who started the container */
static void redirect_messages(void)
{
	dup2(ocre_output_get_messages_fd(output), STDOUT_FILENO);
	dup2(ocre_output_get_messages_fd(output), STDERR_FILENO);
}

/* Who has started a container that is not detached waits until it has ended, and gets the messages until then */
static void container_started(void)
{
	started = true;

	if (config.detached) {
		redirect_messages();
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
static void save_status(void)
{
	if (!exited) {
		/* The process did not say it. A signal has the same number in the system and in the exit status. */

		exit_status = OCRE_W_EXITCODE(0, WIFSIGNALED(wait_status) ? WTERMSIG(wait_status) : OCRE_SIGNAL_ABORT);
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

static void container_ended(void)
{
	const int64_t run_ms = ocred_server_now() - start_time;

	running = false;
	paused = false;

	if (started) {
		redirect_messages();
	}

	/* It was killed while it was starting. This is not a failure to start. */

	started = started || stopped;

	save_status();

	/* If it cannot be started, there is only another try if it has already run */

	if (!stopped && !terminated && started_before &&
	    ocre_restart_next(&restart, started ? exit_status : -1, run_ms)) {
		restart_time = ocred_server_now() + restart.delay_ms;

		/* If it did not start this time, they are still for who has tried it */

		redirect_messages();
	} else {
		if (!terminated) {
			ocre_store_set_restart(&entry, false);
		}

		finish();
	}

	/* Who still waits has started a container that is not detached, or one that did not start */

	respond_waiting(OCRE_IPC_CONTAINER_START, OCRE_IPC_OK, !started ? -1 : config.detached ? 0 : exit_status);
	respond_waiting(OCRE_IPC_CONTAINER_WAIT, started ? OCRE_IPC_OK : OCRE_IPC_ERROR_FAILED, exit_status);
}

static void handle_start(struct client *client, const struct ocre_ipc_request *request)
{
	if (client->fd_count != OCRE_IPC_STDIO_COUNT) {
		fprintf(stderr, "Expected %d file descriptors, but got %zu\n", OCRE_IPC_STDIO_COUNT, client->fd_count);
		ocred_server_respond_result(client, request->command, OCRE_IPC_ERROR_MALFORMED, 0);
		return;
	}

	if (running) {
		ocred_server_respond_result(client, request->command, OCRE_IPC_OK, -1);
		return;
	}

	if (server.listener < 0) {
		/* We are about to end, so nobody would take care of the process. Without a response, who has asked
		 * tries again, and then starts another supervisor.
		 */

		client->state = CLIENT_CLOSED;
		return;
	}

	requested = true;

	/* The log has the output since this moment */

	ocre_output_reset(output);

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
	if (running) {
		client->state = CLIENT_WAITING;
	} else {
		ocred_server_respond_result(client, client->command,
					    started_before ? OCRE_IPC_OK : OCRE_IPC_ERROR_FAILED, previous_status);
	}
}

static int32_t handle_kill(void)
{
	if (!running && restart_time == NEVER) {
		return -1;
	}

	stop();

	return 0;
}

/* The system suspends the process, so this does not depend on the runtime engine. It can still be killed. */
static int32_t handle_pause(void)
{
	if (!pid || !started || stopped || paused || kill(pid, SIGSTOP)) {
		return -1;
	}

	paused = true;

	return 0;
}

static int32_t handle_unpause(void)
{
	if (!pid || !paused || kill(pid, SIGCONT)) {
		return -1;
	}

	paused = false;

	return 0;
}

/* If the container has not started yet, the process receives the signal when it has */
static int send_stop_signal(void)
{
	if (kill(pid, SIGTERM)) {
		return -1;
	}

	if (paused) {
		handle_unpause();
	}

	return 0;
}

/* Ask the container to end. Who requests this has to kill it if it takes too long. */
static int32_t handle_stop(void)
{
	if (!pid) {
		return handle_kill();
	}

	if (stopped) {
		/* It was already requested */

		return 0;
	}

	stopped = true;
	ocre_store_set_restart(&entry, false);

	return send_stop_signal();
}

/* The result is 1 if the container has an input */
static void handle_attach(struct client *client)
{
	int32_t result = -1;

	if (client->fd_count != OCRE_IPC_STDIO_COUNT) {
		ocred_server_respond_result(client, client->command, OCRE_IPC_ERROR_MALFORMED, 0);
		return;
	}

	/* It could also be about to start again */

	if ((running || restart_time != NEVER) && !ocre_output_attach(output, client->fds)) {
		result = config.detached && config.interactive;
	}

	ocred_server_respond_result(client, client->command, OCRE_IPC_OK, result);
}

static int32_t handle_remove(void)
{
	if (running) {
		return -1;
	}

	stop();
	config.auto_remove = true;
	finish();

	return 0;
}

static ocre_container_status_t get_status(void)
{
	if (running) {
		return paused ? OCRE_CONTAINER_STATUS_PAUSED : OCRE_CONTAINER_STATUS_RUNNING;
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
		case OCRE_IPC_CONTAINER_ATTACH:
			handle_attach(client);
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
		case OCRE_IPC_CONTAINER_PAUSE:
			response.result = handle_pause();
			break;
		case OCRE_IPC_CONTAINER_UNPAUSE:
			response.result = handle_unpause();
			break;
		case OCRE_IPC_CONTAINER_STOP:
			response.result = handle_stop();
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

/* The system or the daemon is stopping. The container can still finish its work, but not for as long as it wants. */
static void end_container(void)
{
	/* It must not be blocked by somebody who does not read its output */

	ocre_output_do_not_wait(output);

	if (!pid) {
		return;
	}

	if (!ending) {
		ending = true;
		kill_time = ocred_server_now() + OCRE_SUPERVISOR_STOP_TIMEOUT_MS;

		/* If the user has already stopped it, it got the signal then */

		if (!stopped) {
			send_stop_signal();
		}
	}

	if (ocred_server_now() >= kill_time) {
		/* Only once. Until the process is gone, there is nothing else to do than to wait for it. */

		kill(pid, SIGKILL);
		kill_time = NEVER;
	}
}

/* Returns true if there is still something to do */
static bool step(void)
{
	if (terminated) {
		end_container();
	}

	if (pid && waitpid(pid, &wait_status, WNOHANG) == pid) {
		pid = 0;
	}

	/* After this, because then we have everything that the process has written before it ended */

	receive_messages();
	ocre_output_process(output);

	if (running && !pid && !ocre_output_is_active(output)) {
		if (messages >= 0) {
			close(messages);
			messages = -1;
		}

		container_ended();
	}

	if (!running && !terminated && ocred_server_now() >= restart_time && start_process(NULL, NULL)) {
		/* This is also a failure, so try again later */

		restart_time = ocre_restart_next(&restart, -1, 0) ? ocred_server_now() + restart.delay_ms : NEVER;
	}

	/* The first client did not start the container yet, or is gone */

	const bool starting = server.clients && !requested;

	return running || (!terminated && (restart_time != NEVER || starting));
}

/* The system or the daemon has started. The output is added to the log, because the user did not start the container.
 */
static int start_at_boot(void)
{
	if (ocre_restart_parse(config.restart, &restart)) {
		return -1;
	}

	redirect_messages();
	ocre_store_set_restart(&entry, true);

	requested = true;
	restart_time = ocred_server_now();

	return 0;
}

static int run(int client, bool boot)
{
	char dir[64];
	char control[80];
	sigset_t wait_mask;

	setup_signals(&wait_mask);

	/* The input of a container comes with the request to start it. Ours is the one of who started us, for example
	 * a pipe, and its other end would never see that nobody reads it.
	 */

	const int null_fd = open("/dev/null", O_RDONLY | O_CLOEXEC);

	if (null_fd >= 0 && null_fd != STDIN_FILENO) {
		dup2(null_fd, STDIN_FILENO);
		close(null_fd);
	}

	server = (struct server){
		.wait_mask = &wait_mask,
		.request = handle_request,
		.disconnected = handle_disconnected,
		.listener = -1,
	};

	/* The path of a socket can only have 107 characters, and the one of the working directory can be longer */

	snprintf(dir, sizeof(dir), "/proc/self/fd/%d", entry.dir);
	snprintf(control, sizeof(control), "%s/" STORE_CONTROL_FILE, dir);

	output = ocre_output_open(dir);
	if (!output) {
		return 1;
	}

	started_before = !ocre_store_read_status(&entry, &previous_status);

	if (ocre_store_read_config(&entry, &config) || ocred_server_listen(&server, control, (gid_t)-1) ||
	    ocred_server_add_client(&server, client) || (boot && start_at_boot())) {
		return 1;
	}

	if (write(client, "", 1) != 1) {
		perror("write");
	}

	while (step()) {
		struct pollfd pfds[1 + OCRE_OUTPUT_PFDS] = {{.fd = messages, .events = POLLIN}};

		ocre_output_get_pfds(output, pfds + 1);
		ocred_server_process(&server, pfds, 1 + OCRE_OUTPUT_PFDS,
				     kill_time < restart_time ? kill_time : restart_time);
	}

	if (server.listener >= 0) {
		finish();
	}

	ocred_server_drain(&server);
	ocre_output_process(output);
	ocre_output_close(output);
	ocre_container_config_clear(&config);

	return 0;
}

int ocre_supervisor_start(const char *absolute_workdir, const char *id, const struct store_entry *locked_entry,
			  int client, bool boot)
{
	const int keep[] = {locked_entry->dir, locked_entry->config, client};

	pid_t child = ocre_process_fork(keep, sizeof(keep) / sizeof(keep[0]));
	if (child) {
		return child < 0 ? -1 : 0;
	}

	entry = *locked_entry;
	workdir = absolute_workdir;
	container_id = id;

	ocre_process_end(run(client, boot));
}
