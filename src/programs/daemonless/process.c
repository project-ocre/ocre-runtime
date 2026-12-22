/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <ocre/ocre.h>
#include <ocre/ipc/transport.h>
#include <ocre/output.h>
#include <ocre/platform/log.h>
#include <ocre/runtime/wamr/wasip1.h>

/* The functions of the containers used here are the ones of the library, in container.c, and not the ones in backend.c.
 * Check CMakeLists.txt.
 */
#include "../../ocre/container.h"
#include "../../ocre/ocre.h"

#include "process.h"
#include "state.h"

#define KILL_RETRY_INTERVAL_MS 100
#define KILL_TIMEOUT_MS	       5000

/* The requests are small and sent at once, so this is only for a client that is stuck */
#define CLIENT_TIMEOUT_MS      2000

#define NO_DEADLINE	       INT64_MAX

/* Who is connected to the control socket. Only one at a time, the others wait for their turn. */
struct client {
	int fd;
	int64_t deadline;
	uint8_t *buffer;
	size_t received;
};

struct process {
	const char *id;
	struct ocre_container *container;
	int exit_event;
	bool exited;
	int exit_status;
	int64_t kill_deadline;
	struct ocre_output *output;
	int output_event;
	int targets[2]; /* The original standard output and error, while there are pipes in their place */
	struct client client;
};

/* For container.c. There is only one runtime here. */
const struct ocre_runtime_vtable *ocre_get_runtime(const char *name)
{
	return name && !strcmp(name, wamr_vtable.runtime_name) ? &wamr_vtable : NULL;
}

bool process_has_runtime(const char *name)
{
	return !name || ocre_get_runtime(name);
}

static int64_t now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);

	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Initialize the runtime engine, and create the container on it */
static struct ocre_container *create(const struct process_params *params)
{
	const struct ocre_ipc_request *config = params->config;

	const struct ocre_container_args arguments = {
		.argv = (const char **)config->argv,
		.envp = (const char **)config->envp,
		.capabilities = (const char **)config->capabilities,
		.mounts = (const char **)config->mounts,
	};

	char *rootfs = state_path(params->container_dir, STATE_ROOTFS_DIR);
	if (!rootfs) {
		return NULL;
	}

	/* The standard error is also the one of the container, so only use it for errors, unless the user wants more */

	const char *verbose = getenv("OCRE_VERBOSE");
	if (!verbose || verbose[0] == '\0') {
		__ocre_log_level = 1;
	}

	/* Our own messages can also go to a closed pipe */

	signal(SIGPIPE, SIG_IGN);

	if (wamr_vtable.init()) {
		fprintf(stderr, "Failed to initialize runtime '%s'\n", wamr_vtable.runtime_name);
		free(rootfs);
		return NULL;
	}

	/* Always detached, because we have other things to do while it runs */

	struct ocre_container *container = ocre_container_create(
		params->image_path, access(rootfs, F_OK) ? NULL : rootfs, params->volumes_dir, config->runtime,
		params->id, true, &arguments, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);

	free(rootfs);

	if (!container) {
		wamr_vtable.deinit();
	}

	return container;
}

static void destroy(struct ocre_container *container)
{
	ocre_container_destroy(container);
	wamr_vtable.deinit();
}

int process_check(const struct process_params *params)
{
	struct ocre_container *container = create(params);
	if (!container) {
		return -1;
	}

	destroy(container);

	return 0;
}

static void *wait_thread(void *arg)
{
	struct process *process = arg;

	ocre_container_wait(process->container, &process->exit_status);
	eventfd_write(process->exit_event, 1);

	return NULL;
}

/* Control socket */

static void close_client(struct client *client)
{
	if (client->fd >= 0) {
		close(client->fd);
	}

	free(client->buffer);

	*client = (struct client){.fd = -1};
}

static void accept_client(struct client *client)
{
	int fd = accept4(PROCESS_CONTROL_FD, NULL, NULL, SOCK_CLOEXEC);
	if (fd < 0) {
		return;
	}

	*client = (struct client){
		.fd = fd,
		.deadline = now_ms() + CLIENT_TIMEOUT_MS,
		.buffer = malloc(OCRE_IPC_FRAME_MAX),
	};

	if (!client->buffer) {
		close_client(client);
	}
}

static int kill_container(struct process *process)
{
	/* It can be missed if the container is just about to block, so keep trying until it exits */

	if (process->kill_deadline == NO_DEADLINE) {
		process->kill_deadline = now_ms() + KILL_TIMEOUT_MS;
	}

	/* The user does not want to wait for a slow reader anymore */

	ocre_output_do_not_wait(process->output);

	return process->exited ? 0 : ocre_container_kill(process->container);
}

/* Returns the result. If the runtime cannot do it, the message says so to who has asked for it. */
static int control(const struct process *process, int (*func)(struct ocre_container *), bool supported,
		   const char *operation, char **message)
{
	if (supported) {
		return func(process->container);
	}

	if (asprintf(message, "Container '%s' does not support %s", process->id, operation) < 0) {
		*message = NULL;
	}

	return -1;
}

static void serve(struct process *process, const uint8_t *data, size_t len)
{
	struct ocre_ipc_request request;
	uint8_t *frame;
	size_t frame_len;

	struct ocre_ipc_response response = {.error = ocre_ipc_request_decode(data, len, &request)};

	response.command = request.command;

	if (!response.error && (!request.id || strcmp(request.id, process->id))) {
		response.error = OCRE_IPC_ERROR_NOT_FOUND;
	}

	if (!response.error) {
		switch (request.command) {
			case OCRE_IPC_CONTAINER_KILL:
				response.result = kill_container(process);
				break;
			case OCRE_IPC_CONTAINER_STOP:
				response.result = control(process, ocre_container_stop, wamr_vtable.stop, "stop",
							  &response.string);
				break;
			case OCRE_IPC_CONTAINER_PAUSE:
				response.result = control(process, ocre_container_pause, wamr_vtable.pause, "pause",
							  &response.string);
				break;
			case OCRE_IPC_CONTAINER_UNPAUSE:
				response.result = control(process, ocre_container_unpause, wamr_vtable.unpause,
							  "unpause", &response.string);
				break;
			default:
				/* Everything else is in the files, because it also works if the container is stopped */

				response.error = OCRE_IPC_ERROR_COMMAND;
				break;
		}
	}

	/* This fits in the buffer of the socket, so it does not block. It is fine if nobody is there anymore. */

	if (!ocre_ipc_response_encode(&response, &frame, &frame_len)) {
		ocre_ipc_send(process->client.fd, frame, frame_len, NULL, 0);
		free(frame);
	}

	free(response.string);
	ocre_ipc_request_clear(&request);
}

static void handle_client(struct process *process)
{
	struct client *client = &process->client;
	int fds[OCRE_IPC_STDIO_COUNT];
	size_t fd_count = 0;
	size_t offset, len;

	ssize_t n = ocre_ipc_receive(client->fd, client->buffer + client->received,
				     OCRE_IPC_FRAME_MAX - client->received, fds, &fd_count);

	/* No request needs these */

	for (size_t i = 0; i < fd_count; i++) {
		close(fds[i]);
	}

	if (n > 0) {
		client->received += n;

		int rc = ocre_ipc_frame_decode(client->buffer, client->received, &offset, &len);
		if (!rc) {
			return;
		}

		if (rc > 0) {
			serve(process, client->buffer + offset, len);
		}
	}

	close_client(client);
}

/* Serve the control socket until something happens.
 * Returns zero after the event, or negative if it does not happen after the container is killed.
 */
static int run_until(int event, struct process *process, int signals, int parent)
{
	enum {
		EVENT,
		SIGNALS,
		PARENT,
		CONTROL,
		CLIENT,
		COUNT
	};

	int64_t next_kill = NO_DEADLINE;

	struct pollfd fds[COUNT] = {
		[EVENT] = {.fd = event, .events = POLLIN},
		[SIGNALS] = {.fd = signals, .events = POLLIN},
		[PARENT] = {.fd = parent}, /* Only the hang up. Ignored if negative. */
		[CONTROL] = {.events = POLLIN},
		[CLIENT] = {.events = POLLIN},
	};

	for (;;) {
		/* Whoever is not polled now has a negative file descriptor */

		fds[CONTROL].fd = process->client.fd < 0 ? PROCESS_CONTROL_FD : -1;
		fds[CLIENT].fd = process->client.fd;

		int64_t wake_up = process->client.fd < 0 ? NO_DEADLINE : process->client.deadline;
		if (next_kill < wake_up) {
			wake_up = next_kill;
		}

		int64_t now = now_ms();
		int timeout = wake_up == NO_DEADLINE ? -1 : wake_up > now ? (int)(wake_up - now) : 0;

		int rc = poll(fds, COUNT, timeout);
		if (rc < 0 && errno != EINTR) {
			perror("poll");
			return -1;
		}

		if (rc > 0) {
			if (fds[EVENT].revents) {
				return 0;
			}

			if (fds[SIGNALS].revents || fds[PARENT].revents) {
				/* Both will be ready forever */

				fds[SIGNALS].fd = -1;
				fds[PARENT].fd = -1;

				kill_container(process);
			}

			if (fds[CLIENT].fd >= 0 && fds[CLIENT].revents) {
				handle_client(process);
			}

			if (fds[CONTROL].fd >= 0 && fds[CONTROL].revents) {
				accept_client(&process->client);
			}
		}

		now = now_ms();

		if (process->client.fd >= 0 && now >= process->client.deadline) {
			close_client(&process->client);
		}

		if (process->kill_deadline == NO_DEADLINE) {
			continue;
		}

		if (now >= process->kill_deadline) {
			fprintf(stderr, "The container did not exit\n");
			return -1;
		}

		if (next_kill == NO_DEADLINE) {
			next_kill = now + KILL_RETRY_INTERVAL_MS;
		} else if (now >= next_kill) {
			kill_container(process);
			next_kill = now + KILL_RETRY_INTERVAL_MS;
		}
	}
}

/* From now on, what we and the container write goes to the log */
static int start_output(struct process *process, const struct process_params *params)
{
	const bool keep[2] = {params->keep_stdout, params->keep_stderr};
	int targets[2];
	int pipes[2];

	for (int i = 0; i < 2; i++) {
		int fd = STDOUT_FILENO + i;

		process->targets[i] = fcntl(fd, F_DUPFD_CLOEXEC, 0);
		if (!keep[i]) {
			targets[i] = OCRE_OUTPUT_IGNORED;
		} else {
			targets[i] = params->config->detached ? OCRE_OUTPUT_LOG_ONLY : fd;
		}
	}

	process->output = ocre_output_start(params->container_dir, targets, pipes, process->output_event);
	if (!process->output) {
		return -1;
	}

	for (int i = 0; i < 2; i++) {
		if (pipes[i] >= 0) {
			dup2(pipes[i], STDOUT_FILENO + i);
			close(pipes[i]);
		}
	}

	return 0;
}

/* Wait until everything that was written is in the log and, unless we are interrupted, was received by the user */
static int finish_output(struct process *process, int signals, int parent)
{
	if (!process->output) {
		return 0;
	}

	/* This closes the last copies of the pipes */

	for (int i = 0; i < 2; i++) {
		dup2(process->targets[i], STDOUT_FILENO + i);
		close(process->targets[i]);
	}

	process->exited = true;
	process->kill_deadline = NO_DEADLINE;

	if (run_until(process->output_event, process, signals, parent)) {
		return -1;
	}

	ocre_output_wait(process->output);
	ocre_output_free(process->output);
	process->output = NULL;

	return 0;
}

static void tell_parent(int result)
{
	/* The container runs anyway if there is nobody to listen. Foreground containers are killed later. */

	if (send(PROCESS_PARENT_FD, &result, sizeof(result), MSG_NOSIGNAL) < 0 && errno != EPIPE) {
		perror("send");
	}
}

/* Get the signals that kill the container. The others are left as they are. */
static void get_signals(sigset_t *mask)
{
	static const int optional[] = {SIGINT, SIGHUP, SIGQUIT};
	struct sigaction action;

	/* For example, when the system shuts down */

	sigemptyset(mask);
	sigaddset(mask, SIGTERM);

	/* These come from the terminal, and can be ignored on purpose. For example, by nohup. */

	for (size_t i = 0; i < sizeof(optional) / sizeof(optional[0]); i++) {
		if (!sigaction(optional[i], NULL, &action) && action.sa_handler != SIG_IGN) {
			sigaddset(mask, optional[i]);
		}
	}
}

/* We hold the lock until we exit, so nobody can use the container before this is done */
static int finish(const struct process_params *params, int exit_status)
{
	const struct container_state state = {.status = OCRE_CONTAINER_STATUS_STOPPED, .exit_status = exit_status};

	/* Nobody can control it anymore */

	unlink(params->control_path);

	int rc = state_write(params->container_dir, PROCESS_LOCK_FD, &state);

	return params->config->auto_remove ? state_remove(params->container_dir) : rc;
}

int process_run(const struct process_params *params)
{
	int ret = -1;
	int signals = -1;
	pthread_t thread;
	sigset_t mask;

	struct process process = {
		.id = params->id,
		.exit_event = eventfd(0, EFD_CLOEXEC),
		.output_event = eventfd(0, EFD_CLOEXEC),
		.kill_deadline = NO_DEADLINE,
		.client = {.fd = -1},
	};

	/* The signals were already blocked by who created this process, so none is lost */

	get_signals(&mask);
	sigprocmask(SIG_SETMASK, &mask, NULL);

	signals = signalfd(-1, &mask, SFD_CLOEXEC);

	if (process.exit_event < 0 || process.output_event < 0 || signals < 0) {
		perror("Failed to prepare the process of the container");
		goto error;
	}

	if (start_output(&process, params)) {
		goto error;
	}

	process.container = create(params);
	if (!process.container) {
		goto error;
	}

	/* This must be known before anybody is told that the container has started */

	const struct container_state state = {.status = OCRE_CONTAINER_STATUS_RUNNING, .pid = getpid()};

	if (state_write(params->container_dir, PROCESS_LOCK_FD, &state)) {
		goto error_destroy;
	}

	if (ocre_container_start(process.container)) {
		goto error_destroy;
	}

	int rc = pthread_create(&thread, NULL, wait_thread, &process);
	if (rc) {
		/* Nobody would know when it exits, so do not leave it running */

		fprintf(stderr, "Failed to create thread: %s\n", strerror(rc));
		tell_parent(-1);
		_exit(1);
	}

	tell_parent(0);

	bool detached = params->config->detached;
	if (detached) {
		close(PROCESS_PARENT_FD);
	}

	int parent = detached ? -1 : PROCESS_PARENT_FD;

	rc = run_until(process.exit_event, &process, signals, parent);
	if (!rc) {
		pthread_join(thread, NULL);
		rc = finish_output(&process, signals, parent);
	}

	close_client(&process.client);

	if (rc) {
		/* It is not possible to free the resources in use by the container. Leave it to the operating system.
		 */

		finish(params, OCRE_W_EXITCODE(0, OCRE_SIGNAL_KILL));
		_exit(1);
	}

	ret = finish(params, process.exit_status);

	destroy(process.container);
	close(signals);
	close(process.output_event);
	close(process.exit_event);

	return ret;

error_destroy:
	destroy(process.container);

error:
	finish_output(&process, signals, PROCESS_PARENT_FD);
	close_client(&process.client);

	/* The parent restores the state */

	tell_parent(-1);

	return ret;
}
