/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <uthash/utlist.h>

#include "../../../ocre/util/rm_rf.h"

#include "server.h"

static void close_stdio(struct container *container)
{
	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		if (container->stdio[i] >= 0) {
			close(container->stdio[i]);
			container->stdio[i] = -1;
		}
	}
}

/* Release the files of the client, but keep the file descriptor numbers reserved for the next start */
static void reset_stdio(struct container *container)
{
	int null_fd = open("/dev/null", O_RDWR | O_CLOEXEC);
	if (null_fd < 0) {
		perror("open /dev/null");
		return;
	}

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		if (dup3(null_fd, container->stdio[i], O_CLOEXEC) < 0) {
			perror("dup3");
		}
	}

	close(null_fd);
}

/* Get the directory for the log of a container. It only exists if the container has a root filesystem or a log. */
static char *get_directory(const struct server *server, const char *id)
{
	char *dir;

	return asprintf(&dir, "%s/containers/%s", ocre_context_get_working_directory(server->context), id) < 0 ? NULL
													       : dir;
}

/* The containers of the daemonless program are kept in the same place */
static bool is_other_container(const char *dir)
{
	char *config;

	if (asprintf(&config, "%s/config", dir) < 0) {
		return true;
	}

	bool exists = !access(config, F_OK);

	free(config);

	return exists;
}

struct container *container_create(struct server *server, const struct ocre_ipc_request *request)
{
	struct container *container = calloc(1, sizeof(struct container));
	if (!container) {
		fprintf(stderr, "Failed to allocate memory for container\n");
		return NULL;
	}

	container->server = server;
	container->auto_remove = request->auto_remove;

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		container->stdio[i] = -1;
	}

	/* The runtime needs to know the file descriptors now, but we only get the actual files on start. So, reserve
	 * the file descriptor numbers.
	 */

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		container->stdio[i] = open("/dev/null", O_RDWR | O_CLOEXEC);
		if (container->stdio[i] < 0) {
			perror("open /dev/null");
			goto error;
		}
	}

	const struct ocre_container_args args = {
		.argv = (const char **)request->argv,
		.envp = (const char **)request->envp,
		.capabilities = (const char **)request->capabilities,
		.mounts = (const char **)request->mounts,
	};

	/* We are the ones that remove it, because we still need the handle when it exits */

	container->handle = ocre_context_create_container(
		server->context, request->image, request->runtime, request->id, request->detached, false, &args,
		container->stdio[0], container->stdio[1], container->stdio[2]);
	if (!container->handle) {
		goto error;
	}

	container->dir = get_directory(server, ocre_container_get_id(container->handle));
	if (!container->dir || is_other_container(container->dir)) {
		fprintf(stderr, "The directory of container '%s' is already in use\n",
			ocre_container_get_id(container->handle));
		ocre_context_remove_container(server->context, container->handle);
		goto error;
	}

	LL_APPEND(server->containers, container);

	return container;

error:
	free(container->dir);
	close_stdio(container);
	free(container);

	return NULL;
}

struct container *container_find(struct server *server, const char *id)
{
	struct container *container;

	LL_FOREACH(server->containers, container)
	{
		if (!strcmp(ocre_container_get_id(container->handle), id)) {
			return container;
		}
	}

	return NULL;
}

static void report(struct container *container, bool exited, int start_result, int exit_status)
{
	struct server *server = container->server;

	pthread_mutex_lock(&server->mutex);

	container->event = (struct container_event){
		.started = true,
		.exited = exited,
		.start_result = start_result,
		.exit_status = exit_status,
	};

	pthread_mutex_unlock(&server->mutex);

	/* If the pipe is full, the main thread is going to wake up anyway */

	if (write(server->wake[1], "", 1) < 0 && errno != EAGAIN) {
		perror("write");
	}
}

/* Wait until all the output of the container is copied */
static void finish_output(struct container *container)
{
	int null_fd = open("/dev/null", O_RDWR | O_CLOEXEC);

	/* These are the only copies of the pipes, so this tells that there is nothing else. If this fails, close them,
	 * as it is worse to wait forever.
	 */

	for (int i = STDOUT_FILENO; i <= STDERR_FILENO; i++) {
		if (null_fd < 0 || dup3(null_fd, container->stdio[i], O_CLOEXEC) < 0) {
			perror("Failed to close the output of the container");
			close(container->stdio[i]);
		}
	}

	if (null_fd >= 0) {
		close(null_fd);
	}

	ocre_output_wait(container->output);

	pthread_mutex_lock(&container->server->mutex);

	struct ocre_output *output = container->output;
	container->output = NULL;

	pthread_mutex_unlock(&container->server->mutex);

	ocre_output_free(output);
}

void container_abandon_output(struct container *container)
{
	pthread_mutex_lock(&container->server->mutex);

	if (container->output) {
		ocre_output_do_not_wait(container->output);
	}

	pthread_mutex_unlock(&container->server->mutex);
}

static void *monitor_thread(void *arg)
{
	struct container *container = arg;
	int exit_status = 0;

	/* If the container is not detached, this blocks until it exits */

	int start_result = ocre_container_start(container->handle);

	if (!start_result) {
		if (ocre_container_is_detached(container->handle)) {
			report(container, false, start_result, 0);
		}

		/* If the container is not detached, this only gets the exit status */

		do {
			if (ocre_container_wait(container->handle, &exit_status)) {
				fprintf(stderr, "Failed to wait for container '%s'\n",
					ocre_container_get_id(container->handle));
				break;
			}
		} while (ocre_container_get_status(container->handle) == OCRE_CONTAINER_STATUS_RUNNING);
	}

	finish_output(container);

	report(container, true, start_result, exit_status);

	return NULL;
}

static int set_stdio(struct container *container, const int *fds, const bool *explicit_stdio)
{
	int targets[2];
	int pipes[2];
	int ret = 0;
	bool detached = ocre_container_is_detached(container->handle);

	/* A detached container should not hold the terminal or the pipes of the client that started it. So, unless told
	 * otherwise, it has no input, and its output only goes to the log.
	 */

	if ((!detached || explicit_stdio[STDIN_FILENO]) &&
	    dup3(fds[STDIN_FILENO], container->stdio[STDIN_FILENO], O_CLOEXEC) < 0) {
		perror("dup3");
		return -1;
	}

	/* What was explicitly set is used directly */

	for (int i = 0; i < 2; i++) {
		int stream = STDOUT_FILENO + i;

		targets[i] = explicit_stdio[stream] ? OCRE_OUTPUT_IGNORED
			     : detached		    ? OCRE_OUTPUT_LOG_ONLY
						    : fds[stream];
	}

	if (mkdir(container->dir, 0755) && errno != EEXIST) {
		fprintf(stderr, "Failed to create '%s': %s\n", container->dir, strerror(errno));
		return -1;
	}

	container->output = ocre_output_start(container->dir, targets, pipes, -1);
	if (!container->output) {
		return -1;
	}

	for (int i = 0; i < 2; i++) {
		int stream = STDOUT_FILENO + i;

		if (dup3(pipes[i] < 0 ? fds[stream] : pipes[i], container->stdio[stream], O_CLOEXEC) < 0) {
			perror("dup3");
			ret = -1;
		}

		if (pipes[i] >= 0) {
			close(pipes[i]);
		}
	}

	if (ret) {
		finish_output(container);
	}

	return ret;
}

int container_start(struct server *server, struct container *container, const int *fds, const bool *explicit_stdio)
{
	(void)server;

	if (container->running) {
		fprintf(stderr, "Container '%s' is already running\n", ocre_container_get_id(container->handle));
		return -1;
	}

	if (set_stdio(container, fds, explicit_stdio)) {
		reset_stdio(container);
		return -1;
	}

	/* There is no monitor thread yet, so the mutex is not needed */

	container->event = (struct container_event){0};
	container->must_kill = false;

	int rc = pthread_create(&container->monitor, NULL, monitor_thread, container);
	if (rc) {
		fprintf(stderr, "Failed to create thread: %s\n", strerror(rc));
		finish_output(container);
		reset_stdio(container);
		return -1;
	}

	container->running = true;

	return 0;
}

int container_remove(struct server *server, struct container *container)
{
	if (container->running) {
		fprintf(stderr, "Container '%s' is running\n", ocre_container_get_id(container->handle));
		return -1;
	}

	int rc = ocre_context_remove_container(server->context, container->handle);
	if (rc) {
		return rc;
	}

	LL_DELETE(server->containers, container);

	/* The library only removes it if there is a root filesystem */

	if (!access(container->dir, F_OK) && rm_rf(container->dir)) {
		fprintf(stderr, "Failed to remove '%s'\n", container->dir);
	}

	close_stdio(container);
	free(container->dir);
	free(container);

	return 0;
}

static void notify_clients(struct server *server, const struct container *container,
			   const struct container_event *event)
{
	struct client *client;

	LL_FOREACH(server->clients, client)
	{
		if (client->container != container) {
			continue;
		}

		if (client->state == CLIENT_WAIT_START) {
			server_respond_result(server, client, OCRE_IPC_CONTAINER_START, OCRE_IPC_OK,
					      event->start_result);
		} else if (client->state == CLIENT_WAIT_EXIT && event->exited) {
			server_respond_result(server, client, OCRE_IPC_CONTAINER_WAIT,
					      event->start_result ? OCRE_IPC_ERROR_FAILED : OCRE_IPC_OK,
					      event->exit_status);
		}
	}
}

void containers_process_events(struct server *server)
{
	struct container *container, *tmp;

	LL_FOREACH_SAFE(server->containers, container, tmp)
	{
		if (!container->running) {
			continue;
		}

		pthread_mutex_lock(&server->mutex);

		const struct container_event event = container->event;

		pthread_mutex_unlock(&server->mutex);

		if (event.exited) {
			/* The monitor thread is done, so this does not block */

			pthread_join(container->monitor, NULL);

			container->running = false;
			container->must_kill = false;

			/* Before telling the clients, so they do not need to wait for the end of their own pipes */

			reset_stdio(container);
		}

		if (event.started) {
			notify_clients(server, container, &event);
		}

		/* No client is waiting for it anymore, and their next requests are only handled after this */

		if (event.exited && container->auto_remove && container_remove(server, container)) {
			fprintf(stderr, "Failed to automatically remove container\n");
		}
	}
}

bool containers_kill_pending(struct server *server)
{
	bool pending = false;
	struct container *container;

	LL_FOREACH(server->containers, container)
	{
		if (!container->running || !container->must_kill) {
			continue;
		}

		/* This fails if the container is still starting, and it can be missed if it is just about to run. So,
		 * keep trying until it exits.
		 */

		ocre_container_kill(container->handle);
		container_abandon_output(container);
		pending = true;
	}

	return pending;
}

void containers_kill_all(struct server *server)
{
	struct container *container;

	LL_FOREACH(server->containers, container)
	{
		container->must_kill = true;
	}
}

bool containers_running(const struct server *server)
{
	const struct container *container;

	LL_FOREACH(server->containers, container)
	{
		if (container->running) {
			return true;
		}
	}

	return false;
}
