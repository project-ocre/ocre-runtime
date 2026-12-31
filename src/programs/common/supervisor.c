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
#include <ocre/platform/process_name.h>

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

static pid_t pid;	     /* The process of the container. 0 if there is none. */
static int messages = -1;    /* From this process */
static int wait_status;	     /* How this process ended */
static bool running;	     /* Until the process has ended, and all its output is copied */
static bool failed;	     /* The process has told why it did not start */
static bool requested;	     /* Somebody has requested to start the container */
static bool started;	     /* The container runs, or has run */
static bool exited;	     /* We got the exit status */
static int exit_status;	     /* Only valid if exited */
static bool stopped;	     /* The user does not want it to be running anymore */
static bool paused;	     /* The process is suspended */
static bool started_by_user; /* The last time. Otherwise, it was the restart policy. */
static bool goes_on;	     /* The container goes on if who has started it is gone */
static int64_t start_time;   /* When the process was started */
static int64_t restart_time = NEVER;
static int64_t kill_time = NEVER; /* When to kill the container, because the supervisor has to end */
static bool ending;		  /* The container was already told that the supervisor has to end */
static struct restart restart;
static enum ocre_error_code failure_code; /* Only valid if failed, and the text too */
static struct process_text failure_text;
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
static int start_process(const int *fds, const bool *direct, struct ocre_error *error)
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
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to open '/dev/null'");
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
			ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to prepare the input of the container");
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
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to prepare the output of the container");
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
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to save the status of the container");

		/* A part of this could already be there, but the container was not started */

		restore_status();
		goto finish;
	}

	started = false;
	started_by_user = fds != NULL;
	exited = false;
	failed = false;
	failure_text.len = 0;
	start_time = ocred_server_now();
	restart_time = NEVER;

	pid = ocre_process_start(&params, &messages);
	if (pid < 0) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to create the process of the container: %s",
			       strerror(errno));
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

/* Tell the clients that are waiting for this. With the exit status, unless it is NULL, or with the error if there is
 * one.
 */
static void respond_waiting(enum ocre_ipc_request request, const struct ocre_error *error, const int *status)
{
	struct client *client;
	struct ocre_ipc_message answer = {0};

	if (!error->code && status) {
		ocre_answer_add_exit_status(&answer, *status);
	}

	ocre_answer_set_error(&answer, error);

	LL_FOREACH(server.clients, client)
	{
		if (client->state == CLIENT_WAITING && client->request == request) {
			ocred_server_respond(client, &answer);
		}
	}

	ocre_ipc_clear(&answer);
}

/* From now on, our messages do not go to who started the container. This terminal could stop to take them, and then we
 * would not answer anybody.
 */
static void redirect_messages(void)
{
	dup2(ocre_output_get_messages_fd(output), STDOUT_FILENO);
	dup2(ocre_output_get_messages_fd(output), STDERR_FILENO);
}

/* Who has started a container that is not detached waits until it has ended. The messages of the runtime engine still
 * go there, because they are from the process of the container.
 */
static void container_started(void)
{
	started = true;
	redirect_messages();

	if (config.detached) {
		const struct ocre_error none = {0};

		respond_waiting(OCRE_IPC_START, &none, NULL);
	}
}

static void receive_messages(void)
{
	struct process_message message;

	/* They are smaller than PIPE_BUF, so there is never a part of one. After a failure, there is only its text. */

	while (messages >= 0) {
		ssize_t len = failed ? ocre_process_read_text(messages, &failure_text)
				     : read(messages, &message, sizeof(message));
		if (len < 0) {
			return;
		}

		if (len == 0 || (!failed && len != sizeof(message))) {
			close(messages);
			messages = -1;
		} else if (failed) {
			/* There can be more of the text */

			continue;
		} else if (message.type == PROCESS_STARTED) {
			container_started();
		} else if (message.type == PROCESS_FAILED) {
			failed = true;
			failure_code = message.code;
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
static int finish(bool wait_for_readers, struct ocre_error *error)
{
	int rc = 0;

	close(server.listener);
	server.listener = -1;
	unlinkat(entry.dir, STORE_CONTROL_FILE, 0);
	ocre_output_process(output);
	ocre_output_end(output);

	if (config.auto_remove) {
		char *containers_dir = ocre_store_path(workdir, "containers");

		if (wait_for_readers) {
			ocre_output_wait_for_readers(output);
		}

		if (containers_dir) {
			rc = ocre_store_remove(containers_dir, container_id, error);
		}

		free(containers_dir);
	}

	return rc;
}

/* Why the container did not start */
static void get_failure(struct ocre_error *error)
{
	if (failed) {
		ocre_process_set_error(error, failure_code, &failure_text);
	} else if (WIFSIGNALED(wait_status)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The process of container '%s' was ended by signal %d",
			       container_id, WTERMSIG(wait_status));
	} else {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The process of container '%s' ended before it was started",
			       container_id);
	}
}

static void container_ended(void)
{
	const struct ocre_error none = {0};
	struct ocre_error error = {0};
	const int64_t run_ms = ocred_server_now() - start_time;

	running = false;
	paused = false;

	if (started) {
		redirect_messages();
	}

	/* It was killed while it was starting. This is not a failure to start. */

	started = started || stopped;

	save_status();

	if (!started) {
		get_failure(&error);

		if (!started_by_user) {
			/* Nobody has asked for it, so it is only in the log, before the end */

			fprintf(stderr, "Failed to start container '%s': %s\n", container_id, error.text);
		}
	}

	/* If it cannot be started, there is only another try if it has already run, and if the user does not know about
	 * the failure
	 */

	if (!stopped && !terminated && started_before && (started || !started_by_user) &&
	    ocre_restart_next(&restart, started ? exit_status : -1, run_ms)) {
		restart_time = ocred_server_now() + restart.delay_ms;

		/* If it did not start this time, they are still for who has tried it */

		redirect_messages();
	} else {
		if (!terminated) {
			ocre_store_set_restart(&entry, false);
		}

		finish(true, NULL);
	}

	/* Who still waits has started a container that is not detached, or one that did not start */

	respond_waiting(OCRE_IPC_START, &error, config.detached ? NULL : &exit_status);
	respond_waiting(OCRE_IPC_WAIT, &error, &exit_status);
	respond_waiting(OCRE_IPC_STOP, &none, NULL);
	respond_waiting(OCRE_IPC_KILL, &none, NULL);
	ocre_error_clear(&error);
}

/* The next functions serve the requests. They either set the error, or change the state of the client if the answer
 * comes later. The texts are the same as in the Ocre Library.
 */

static void set_not_running(struct ocre_error *error)
{
	ocre_error_set(error, OCRE_ERROR_NOT_RUNNING, "Container '%s' is not running", container_id);
}

/* state is the word for a container that is not paused */
static void set_running(struct ocre_error *error, const char *state)
{
	ocre_error_set(error, OCRE_ERROR_IN_USE, "Container '%s' is %s", container_id, paused ? "paused" : state);
}

static void handle_start(struct client *client, const struct ocre_ipc_message *request, struct ocre_error *error)
{
	/* The files that the container uses itself */

	const bool direct[OCRE_IPC_STDIO_COUNT] = {ocre_ipc_get(request, "direct_stdin"),
						   ocre_ipc_get(request, "direct_stdout"),
						   ocre_ipc_get(request, "direct_stderr")};

	if (running) {
		set_running(error, "already running");
		return;
	}

	if (server.listener < 0) {
		/* We are about to end, so nobody would take care of the process. Without an answer, who has asked
		 * tries again, and then starts another supervisor.
		 */

		client->state = CLIENT_CLOSED;
		return;
	}

	requested = true;

	/* The log has the output since this moment */

	ocre_output_reset(output);

	/* If this fails, it does not start later by itself either. The user knows about it now. */

	restart_time = NEVER;
	stopped = false;
	goes_on = ocre_ipc_get(request, "keep");

	if (ocre_restart_parse(config.restart, &restart)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Invalid restart policy '%s'", config.restart);
		return;
	}

	if (start_process(client->fds, direct, error)) {
		return;
	}

	ocre_store_set_restart(&entry, restart.policy != RESTART_NO);

	client->state = CLIENT_WAITING;
}

/* To be checked before the container is stopped or killed, so that nothing happens after a mistake */
static bool is_wait_valid(const struct ocre_ipc_message *request, struct ocre_error *error)
{
	(void)ocre_answer_get_wait(request, error);

	return !error->code;
}

static void handle_wait(struct client *client, struct ocre_ipc_message *answer, struct ocre_error *error)
{
	if (running) {
		client->state = CLIENT_WAITING;
	} else if (!started_before) {
		ocre_error_set(error, OCRE_ERROR_NOT_RUNNING, "Container '%s' has not started", container_id);
	} else {
		ocre_answer_add_exit_status(answer, previous.exit_status);
	}
}

static void handle_kill(struct ocre_error *error)
{
	if (!running && restart_time == NEVER) {
		set_not_running(error);
	} else {
		stop();
	}
}

/* The system suspends the process, so this does not depend on the runtime engine. It can still be killed. */
static void handle_pause(struct ocre_error *error)
{
	if (!pid || !started || paused || kill(pid, SIGSTOP)) {
		set_not_running(error);
	} else {
		paused = true;
	}
}

static void handle_unpause(struct ocre_error *error)
{
	if (!pid || !paused || kill(pid, SIGCONT)) {
		ocre_error_set(error, OCRE_ERROR_NOT_RUNNING, "Container '%s' is not paused", container_id);
	} else {
		paused = false;
	}
}

/* If the container has not started yet, the process receives the signal when it has */
static void send_stop_signal(struct ocre_error *error)
{
	if (kill(pid, SIGTERM)) {
		set_not_running(error);
	} else if (paused) {
		handle_unpause(NULL);
	}
}

/* The answer comes when the container has ended. When this time is over, it is killed. After "kill", the time is always
 * the same. */
static void wait_for_end(struct client *client, const struct ocre_ipc_message *request, struct ocre_error *error)
{
	const int wait_ms = ocre_answer_get_wait(request, error);

	if (wait_ms >= 0 && !error->code && running) {
		client->state = CLIENT_WAITING;
		client->end_time =
			ocred_server_now() + (request->request == OCRE_IPC_KILL ? OCRE_KILL_TIMEOUT_MS : wait_ms);
	}
}

/* Look if somebody has waited for too long. Returns when this is next. */
static int64_t check_waiting(void)
{
	int64_t next = NEVER;
	struct client *client;
	const int64_t now = ocred_server_now();

	LL_FOREACH(server.clients, client)
	{
		if (client->state != CLIENT_WAITING ||
		    (client->request != OCRE_IPC_STOP && client->request != OCRE_IPC_KILL)) {
			continue;
		}

		if (client->end_time <= now && client->request == OCRE_IPC_STOP) {
			stop();
			client->request = OCRE_IPC_KILL;
			client->end_time = now + OCRE_KILL_TIMEOUT_MS;
		} else if (client->end_time <= now) {
			struct ocre_error error = {0};
			struct ocre_ipc_message answer = {0};

			ocre_error_set(&error, OCRE_ERROR_FAILED, "Container '%s' was killed, but it has not ended yet",
				       container_id);
			ocre_answer_set_error(&answer, &error);
			ocred_server_respond(client, &answer);
			ocre_ipc_clear(&answer);
			ocre_error_clear(&error);
			continue;
		}

		next = client->end_time < next ? client->end_time : next;
	}

	return next;
}

/* Ask the container to end. Without "wait", who requests this has to kill it if it takes too long. */
static void handle_stop(struct ocre_error *error)
{
	if (!pid) {
		handle_kill(error);
	} else if (!stopped) {
		stopped = true;
		ocre_store_set_restart(&entry, false);
		send_stop_signal(error);
	} else if (paused) {
		/* It was already requested, but somebody has paused it before it could end */

		handle_unpause(NULL);
	}
}

/* The answer comes immediately, and tells if the container has an input */
static void handle_attach(const struct client *client, struct ocre_ipc_message *answer, struct ocre_error *error)
{
	/* It could also be about to start again */

	if (!running && restart_time == NEVER) {
		set_not_running(error);
	} else if (ocre_output_attach(output, client->fds)) {
		/* The Ocre Library does not have this reason */

		answer->error = OCRE_IPC_ERROR_BUSY;
		ocre_ipc_add(answer, "message", "Too many clients are attached to the container");
	} else {
		ocre_ipc_add(answer, "input", config.detached && config.interactive ? "1" : NULL);
	}
}

static void handle_remove(struct client *client, struct ocre_error *error)
{
	if (running) {
		set_running(error, "running");
		return;
	}

	if (server.listener < 0) {
		/* We are about to end, and the directory could already belong to a new container with the same name.
		 * Check handle_start().
		 */

		client->state = CLIENT_CLOSED;
		return;
	}

	stop();
	config.auto_remove = true;
	finish(false, error);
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
	struct ocre_error error = {0};
	struct ocre_ipc_message answer = {0};

	switch (request->request) {
		case OCRE_IPC_START:
			handle_start(client, request, &error);
			break;
		case OCRE_IPC_WAIT:
			handle_wait(client, &answer, &error);
			break;
		case OCRE_IPC_ATTACH:
			handle_attach(client, &answer, &error);
			break;
		case OCRE_IPC_CONTAINERS:
			ocre_answer_add_container(&answer, container_id, config.image, get_status(), config.detached);
			break;
		case OCRE_IPC_REMOVE:
			handle_remove(client, &error);
			break;
		case OCRE_IPC_KILL:
			if (is_wait_valid(request, &error)) {
				handle_kill(&error);
				wait_for_end(client, request, &error);
			}
			break;
		case OCRE_IPC_PAUSE:
			handle_pause(&error);
			break;
		case OCRE_IPC_UNPAUSE:
			handle_unpause(&error);
			break;
		case OCRE_IPC_STOP:
			if (is_wait_valid(request, &error)) {
				handle_stop(&error);
				wait_for_end(client, request, &error);
			}
			break;
		default:
			answer.error = OCRE_IPC_ERROR_UNKNOWN_REQUEST;
			break;
	}

	ocre_answer_set_error(&answer, &error);
	ocre_error_clear(&error);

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

		/* If the user has already stopped it, it got the signal then. It could be paused since. */

		if (!stopped) {
			send_stop_signal(NULL);
		} else if (paused) {
			handle_unpause(NULL);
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

	struct ocre_error error = {0};

	if (!running && !terminated && ocred_server_now() >= restart_time && start_process(NULL, NULL, &error)) {
		/* This is also a failure, so try again later */

		fprintf(stderr, "Failed to start container '%s': %s\n", container_id, error.text);
		restart_time = ocre_restart_next(&restart, -1, 0) ? ocred_server_now() + restart.delay_ms : NEVER;
	}

	ocre_error_clear(&error);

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

		int64_t next = check_waiting();

		next = kill_time < next ? kill_time : next;
		next = restart_time < next ? restart_time : next;

		ocre_output_get_pfds(output, pfds + 1);
		ocred_server_process(&server, pfds, 1 + OCRE_OUTPUT_PFDS, next);
	}

	if (server.listener >= 0) {
		finish(true, NULL);
	}

	ocred_server_drain(&server);
	ocre_output_process(output);
	ocre_output_close(output);
	ocre_container_config_clear(&config);
	free(failure_text.text);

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

	ocre_platform_set_process_name("ocre-supervisor", "ocre: supervisor %s", id);

	ocre_process_end(run(client, boot));
}
