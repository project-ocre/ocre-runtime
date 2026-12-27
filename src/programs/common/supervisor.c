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

#include "answer.h"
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
static bool goes_on;	   /* The container goes on if who has started it is gone */
static int64_t start_time; /* When the process was started */
static int64_t restart_time = NEVER;
static int64_t kill_time = NEVER; /* When to kill the container, because the supervisor has to end */
static bool ending;		  /* The container was already told that the supervisor has to end */
static struct restart restart;
static struct ocre_output *output;

/* What was in the directory before we started the container */
static bool started_before;
static struct store_status previous;

static volatile sig_atomic_t terminated;

static void terminate(int signum)
{
	(void)signum;

	terminated = 1;
}

/* Only to interrupt what the process waits for */
static void interrupt(int signum)
{
	(void)signum;
}

/* These signals are blocked, except while waiting for them. SIGALRM is never blocked, whoever started us, because the
 * output needs it.
 */
static void setup_signals(sigset_t *wait_mask)
{
	sigset_t signals;
	const struct sigaction terminate_action = {.sa_handler = terminate};
	const struct sigaction interrupt_action = {.sa_handler = interrupt};

	sigaction(SIGTERM, &terminate_action, NULL);
	sigaction(SIGINT, &terminate_action, NULL);
	sigaction(SIGCHLD, &interrupt_action, NULL);
	sigaction(SIGALRM, &interrupt_action, NULL);

	sigemptyset(&signals);
	sigaddset(&signals, SIGTERM);
	sigaddset(&signals, SIGINT);
	sigaddset(&signals, SIGCHLD);
	sigprocmask(SIG_SETMASK, &signals, wait_mask);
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
		ocre_store_write_status(&entry, &previous);
	} else {
		ocre_store_clear_status(&entry);
	}
}

/* Start the process of the container. Without the files of a client, it has no input, and its output goes to the log.
 */
static int start_process(const int *fds, const bool *direct)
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

	if (fds && (!config.detached || direct[STDIN_FILENO])) {
		params.stdio[STDIN_FILENO] = fds[STDIN_FILENO];
	} else if (config.interactive) {
		input_fd = ocre_output_start_input(output);
		if (input_fd < 0) {
			goto finish;
		}

		params.stdio[STDIN_FILENO] = input_fd;
	}

	for (int i = 0; fds && i < 2; i++) {
		if (direct[STDOUT_FILENO + i]) {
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

	const struct store_status unknown = {.exit_status = STORE_STATUS_UNKNOWN};

	if (ocre_store_write_status(&entry, &unknown)) {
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
	if (restart_time != NEVER) {
		/* It has ended by itself, but only now it does not start again */

		previous.stopped = true;
		ocre_store_write_status(&entry, &previous);
	}

	stopped = true;
	restart_time = NEVER;
	ocre_store_set_restart(&entry, false);

	/* The user does not want to wait for a slow reader anymore either */

	ocre_output_do_not_wait(output);

	if (pid) {
		kill(pid, SIGKILL);
	}
}

/* Tell the clients that are waiting for this. With the exit status, unless it is NULL. */
static void respond_waiting(enum ocre_ipc_request request, enum ocre_ipc_error error, const int *status)
{
	struct client *client;
	struct ocre_ipc_message answer = {.error = error};

	if (!error && status) {
		ocre_answer_add_exit_status(&answer, *status);
	}

	LL_FOREACH(server.clients, client)
	{
		if (client->state == CLIENT_WAITING && client->request == request) {
			ocred_server_respond(client, &answer);
		}
	}

	ocre_ipc_clear(&answer);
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
		respond_waiting(OCRE_IPC_START, OCRE_IPC_OK, NULL);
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
		started_before = true;
		previous = (struct store_status){.exit_status = exit_status, .stopped = stopped || ending};
		ocre_store_write_status(&entry, &previous);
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

	const enum ocre_ipc_error error = started ? OCRE_IPC_OK : OCRE_IPC_ERROR_FAILED;

	respond_waiting(OCRE_IPC_START, error, config.detached ? NULL : &exit_status);
	respond_waiting(OCRE_IPC_WAIT, error, &exit_status);
}

/* Returns an error, or changes the state of the client */
static enum ocre_ipc_error handle_start(struct client *client, const struct ocre_ipc_message *request)
{
	/* The files that the container uses itself */

	const bool direct[OCRE_IPC_STDIO_COUNT] = {ocre_ipc_get(request, "direct_stdin"),
						   ocre_ipc_get(request, "direct_stdout"),
						   ocre_ipc_get(request, "direct_stderr")};

	if (running) {
		return OCRE_IPC_ERROR_IN_USE;
	}

	if (server.listener < 0) {
		/* We are about to end, so nobody would take care of the process. Without an answer, who has asked
		 * tries again, and then starts another supervisor.
		 */

		client->state = CLIENT_CLOSED;
		return OCRE_IPC_OK;
	}

	requested = true;

	/* The log has the output since this moment */

	ocre_output_reset(output);

	stopped = false;
	goes_on = ocre_ipc_get(request, "keep");

	if (ocre_restart_parse(config.restart, &restart) || start_process(client->fds, direct)) {
		return OCRE_IPC_ERROR_FAILED;
	}

	ocre_store_set_restart(&entry, restart.policy != RESTART_NO);

	client->state = CLIENT_WAITING;

	return OCRE_IPC_OK;
}

static enum ocre_ipc_error handle_wait(struct client *client, struct ocre_ipc_message *answer)
{
	if (running) {
		client->state = CLIENT_WAITING;
	} else if (!started_before) {
		return OCRE_IPC_ERROR_NOT_RUNNING;
	} else {
		ocre_answer_add_exit_status(answer, previous.exit_status);
	}

	return OCRE_IPC_OK;
}

static enum ocre_ipc_error handle_kill(void)
{
	if (!running && restart_time == NEVER) {
		return OCRE_IPC_ERROR_NOT_RUNNING;
	}

	stop();

	return OCRE_IPC_OK;
}

/* The system suspends the process, so this does not depend on the runtime engine. It can still be killed. */
static enum ocre_ipc_error handle_pause(void)
{
	if (!pid || !started || stopped || paused || kill(pid, SIGSTOP)) {
		return OCRE_IPC_ERROR_NOT_RUNNING;
	}

	paused = true;

	return OCRE_IPC_OK;
}

static enum ocre_ipc_error handle_unpause(void)
{
	if (!pid || !paused || kill(pid, SIGCONT)) {
		return OCRE_IPC_ERROR_NOT_RUNNING;
	}

	paused = false;

	return OCRE_IPC_OK;
}

/* If the container has not started yet, the process receives the signal when it has */
static enum ocre_ipc_error send_stop_signal(void)
{
	if (kill(pid, SIGTERM)) {
		return OCRE_IPC_ERROR_NOT_RUNNING;
	}

	if (paused) {
		handle_unpause();
	}

	return OCRE_IPC_OK;
}

/* Ask the container to end. Who requests this has to kill it if it takes too long. */
static enum ocre_ipc_error handle_stop(void)
{
	if (!pid) {
		return handle_kill();
	}

	if (stopped) {
		/* It was already requested */

		return OCRE_IPC_OK;
	}

	stopped = true;
	ocre_store_set_restart(&entry, false);

	return send_stop_signal();
}

/* The answer comes immediately, and tells if the container has an input */
static enum ocre_ipc_error handle_attach(const struct client *client, struct ocre_ipc_message *answer)
{
	/* It could also be about to start again */

	if (!running && restart_time == NEVER) {
		return OCRE_IPC_ERROR_NOT_RUNNING;
	}

	if (ocre_output_attach(output, client->fds)) {
		return OCRE_IPC_ERROR_BUSY;
	}

	ocre_ipc_add(answer, "input", config.detached && config.interactive ? "1" : NULL);

	return OCRE_IPC_OK;
}

static enum ocre_ipc_error handle_remove(void)
{
	if (running) {
		return OCRE_IPC_ERROR_IN_USE;
	}

	stop();
	config.auto_remove = true;
	finish();

	return OCRE_IPC_OK;
}

static ocre_container_status_t get_status(void)
{
	if (running) {
		return paused ? OCRE_CONTAINER_STATUS_PAUSED : OCRE_CONTAINER_STATUS_RUNNING;
	}

	return ocre_answer_get_status(started_before, previous.stopped);
}

static void handle_request(struct client *client, const struct ocre_ipc_message *request)
{
	struct ocre_ipc_message answer = {0};

	switch (request->request) {
		case OCRE_IPC_START:
			answer.error = handle_start(client, request);
			break;
		case OCRE_IPC_WAIT:
			answer.error = handle_wait(client, &answer);
			break;
		case OCRE_IPC_ATTACH:
			answer.error = handle_attach(client, &answer);
			break;
		case OCRE_IPC_CONTAINERS:
			ocre_answer_add_container(&answer, container_id, config.image, get_status(), config.detached);
			break;
		case OCRE_IPC_REMOVE:
			answer.error = handle_remove();
			break;
		case OCRE_IPC_KILL:
			answer.error = handle_kill();
			break;
		case OCRE_IPC_PAUSE:
			answer.error = handle_pause();
			break;
		case OCRE_IPC_UNPAUSE:
			answer.error = handle_unpause();
			break;
		case OCRE_IPC_STOP:
			answer.error = handle_stop();
			break;
		default:
			answer.error = OCRE_IPC_ERROR_UNKNOWN_REQUEST;
			break;
	}

	/* If it waits, the answer comes later */

	if (client->state == CLIENT_RECEIVING) {
		ocred_server_respond(client, &answer);
	}

	ocre_ipc_clear(&answer);
}

static void handle_disconnected(const struct client *client)
{
	if (client->request != OCRE_IPC_START || config.detached) {
		return;
	}

	if (goes_on) {
		/* From now on, it is as if it was detached */

		redirect_messages();
		ocre_output_close_targets(output);
	} else {
		/* Who has started the container does not want it anymore */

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

	started_before = !ocre_store_read_status(&entry, &previous);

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
