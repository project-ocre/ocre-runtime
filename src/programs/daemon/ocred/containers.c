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
#include <unistd.h>

#include <uthash/utlist.h>

#include "../../../ocre/context.h"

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

static struct container *add_container(struct server *server, const char *id,
				       const struct ocre_container_config *config, bool load)
{
	struct container *container = calloc(1, sizeof(struct container));
	if (!container) {
		fprintf(stderr, "Failed to allocate memory for container\n");
		return NULL;
	}

	container->server = server;
	container->auto_remove = config->auto_remove;

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		container->stdio[i] = -1;
	}

	/* The runtime engine needs to know the file descriptors now, but we only get the actual files on start. So,
	 * reserve the file descriptor numbers.
	 */

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		container->stdio[i] = open("/dev/null", O_RDWR | O_CLOEXEC);
		if (container->stdio[i] < 0) {
			perror("open /dev/null");
			goto error;
		}
	}

	if (load) {
		container->handle = ocre_context_load_container(server->context, id, config, container->stdio[0],
								container->stdio[1], container->stdio[2]);
	} else {
		const struct ocre_container_args args = {
			.argv = (const char **)config->argv,
			.envp = (const char **)config->envp,
			.capabilities = (const char **)config->capabilities,
			.mounts = (const char **)config->mounts,
		};

		/* We are the ones that remove it, because we still need the handle when it exits */

		container->handle = ocre_context_create_container(server->context, config->image, config->runtime, id,
								  config->detached, false, &args, container->stdio[0],
								  container->stdio[1], container->stdio[2]);
	}

	if (!container->handle) {
		goto error;
	}

	LL_APPEND(server->containers, container);

	return container;

error:
	close_stdio(container);
	free(container);

	return NULL;
}

struct ocre_container_config ocred_get_config(const struct ocre_ipc_request *request)
{
	return (struct ocre_container_config){
		.image = request->image,
		.runtime = request->runtime,
		.detached = request->detached,
		.auto_remove = request->auto_remove,
		.restart = request->restart,
		.argv = request->argv,
		.envp = request->envp,
		.capabilities = request->capabilities,
		.mounts = request->mounts,
	};
}

struct container *ocred_container_create(struct server *server, const struct ocre_ipc_request *request)
{
	const struct ocre_container_config config = ocred_get_config(request);

	return add_container(server, request->id, &config, false);
}

struct container *ocred_container_load(struct server *server, const char *id,
				       const struct ocre_container_config *config)
{
	return add_container(server, id, config, true);
}

struct container *ocred_container_find(struct server *server, const char *id)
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

	report(container, true, start_result, exit_status);

	return NULL;
}

static int set_stdio(struct container *container, const int *fds, const bool *explicit_stdio)
{
	bool detached = ocre_container_is_detached(container->handle);

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		int fd = fds[i];

		/* A detached container should not hold the terminal or the pipes of the client that started it. So,
		 * unless told otherwise, its output goes to the output of the daemon, and it has no input.
		 */

		if (detached && !explicit_stdio[i]) {
			if (i == STDIN_FILENO) {
				continue;
			}
			fd = i;
		}

		if (dup3(fd, container->stdio[i], O_CLOEXEC) < 0) {
			perror("dup3");
			return -1;
		}
	}

	return 0;
}

int ocred_container_start(struct server *server, struct container *container, const int *fds,
			  const bool *explicit_stdio)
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
		reset_stdio(container);
		return -1;
	}

	container->running = true;

	return 0;
}

/* Free what the server knows about a container that was removed from the context */
static void forget(struct server *server, struct container *container)
{
	LL_DELETE(server->containers, container);

	close_stdio(container);
	free(container);
}

int ocred_container_remove(struct server *server, struct container *container)
{
	if (container->running) {
		fprintf(stderr, "Container '%s' is running\n", ocre_container_get_id(container->handle));
		return -1;
	}

	int rc = ocre_context_remove_container(server->context, container->handle);
	if (rc) {
		return rc;
	}

	forget(server, container);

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
			ocred_server_respond_result(server, client, OCRE_IPC_CONTAINER_START, OCRE_IPC_OK,
						    event->start_result);
		} else if (client->state == CLIENT_WAIT_EXIT && event->exited) {
			ocred_server_respond_result(server, client, OCRE_IPC_CONTAINER_WAIT,
						    event->start_result ? OCRE_IPC_ERROR_FAILED : OCRE_IPC_OK,
						    event->exit_status);
		}
	}
}

void ocred_containers_process_events(struct server *server)
{
	struct container *container, *tmp;

	LL_FOREACH_SAFE(server->containers, container, tmp)
	{
		bool removed = false;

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

			if (server->exited) {
				server->exited(event.start_result, event.exit_status);
			}

			/* Also before telling the clients, so they do not find it anymore */

			if (container->auto_remove) {
				removed = !ocre_context_remove_container(server->context, container->handle);
				if (!removed) {
					fprintf(stderr, "Failed to automatically remove container\n");
				}
			}
		}

		if (event.started) {
			notify_clients(server, container, &event);
		}

		if (removed) {
			forget(server, container);
		}
	}
}

bool ocred_containers_kill_pending(struct server *server)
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
		pending = true;
	}

	return pending;
}

void ocred_containers_kill_all(struct server *server)
{
	struct container *container;

	LL_FOREACH(server->containers, container)
	{
		container->must_kill = true;
	}
}

bool ocred_containers_running(const struct server *server)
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
