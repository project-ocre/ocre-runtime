/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <uthash/utlist.h>

#include "server.h"

static void handle_create_container(struct server *server, struct client *client,
				    const struct ocre_ipc_request *request)
{
	const struct container *container = ocred_container_create(server, request);

	const struct ocre_ipc_response response = {
		.command = request->command,
		.error = container ? OCRE_IPC_OK : OCRE_IPC_ERROR_FAILED,
		.string = container ? (char *)ocre_container_get_id(container->handle) : NULL,
	};

	ocred_server_respond(server, client, &response);
}

static void handle_get_containers(struct server *server, struct client *client, const struct ocre_ipc_request *request)
{
	int count = 0;
	const struct container *container;

	LL_COUNT(server->containers, container, count);

	char **ids = calloc(count + 1, sizeof(char *));
	if (!ids) {
		ocred_server_respond_result(server, client, request->command, OCRE_IPC_ERROR_NO_MEMORY, 0);
		return;
	}

	int i = 0;
	LL_FOREACH(server->containers, container)
	{
		if (i >= request->max_size) {
			break;
		}

		ids[i++] = (char *)ocre_container_get_id(container->handle);
	}

	const struct ocre_ipc_response response = {
		.command = request->command,
		.result = i,
		.strings = ids,
	};

	ocred_server_respond(server, client, &response);

	free(ids);
}

static void handle_get_working_directory(struct server *server, struct client *client,
					 const struct ocre_ipc_request *request)
{
	/* The client might be running from another directory */

	char *path = realpath(ocre_context_get_working_directory(server->context), NULL);
	if (!path) {
		perror("realpath");
	}

	const struct ocre_ipc_response response = {
		.command = request->command,
		.error = path ? OCRE_IPC_OK : OCRE_IPC_ERROR_FAILED,
		.string = path,
	};

	ocred_server_respond(server, client, &response);

	free(path);
}

static void handle_start(struct server *server, struct client *client, struct container *container,
			 const struct ocre_ipc_request *request)
{
	if (client->fd_count != OCRE_IPC_STDIO_COUNT) {
		fprintf(stderr, "Expected %d file descriptors, but got %zu\n", OCRE_IPC_STDIO_COUNT, client->fd_count);
		ocred_server_respond_result(server, client, request->command, OCRE_IPC_ERROR_MALFORMED, 0);
		return;
	}

	int rc = ocred_container_start(server, container, client->fds, request->explicit_stdio);
	if (rc) {
		if (server->exited && !container->running) {
			server->exited(rc, 0);
		}

		if (container->auto_remove && !container->running) {
			ocred_container_remove(server, container);
		}

		ocred_server_respond_result(server, client, request->command, OCRE_IPC_OK, rc);
		return;
	}

	client->container = container;
	client->state = CLIENT_WAIT_START;
}

static void handle_wait(struct server *server, struct client *client, struct container *container,
			const struct ocre_ipc_request *request)
{
	if (container->running) {
		client->container = container;
		client->state = CLIENT_WAIT_EXIT;
		return;
	}

	/* This does not block, because the container is not running */

	int exit_status = 0;
	int rc = ocre_container_wait(container->handle, &exit_status);

	ocred_server_respond_result(server, client, request->command, rc ? OCRE_IPC_ERROR_FAILED : OCRE_IPC_OK,
				    exit_status);
}

static ocre_container_status_t get_status(const struct container *container)
{
	ocre_container_status_t status = ocre_container_get_status(container->handle);

	/* The monitor thread is about to start the container, or has not reported the exit yet. Until then, it is not
	 * possible to start it again or to remove it, so do not let the client think so.
	 */

	if (container->running && status != OCRE_CONTAINER_STATUS_PAUSED) {
		return OCRE_CONTAINER_STATUS_RUNNING;
	}

	return status;
}

static void handle_container_request(struct server *server, struct client *client, struct container *container,
				     const struct ocre_ipc_request *request)
{
	int32_t result = 0;

	switch (request->command) {
		case OCRE_IPC_GET_CONTAINER:
			break;
		case OCRE_IPC_REMOVE_CONTAINER:
			result = ocred_container_remove(server, container);
			break;
		case OCRE_IPC_CONTAINER_START:
			handle_start(server, client, container, request);
			return;
		case OCRE_IPC_CONTAINER_WAIT:
			handle_wait(server, client, container, request);
			return;
		case OCRE_IPC_CONTAINER_GET_STATUS:
			result = get_status(container);
			break;
		case OCRE_IPC_CONTAINER_GET_IMAGE: {
			const struct ocre_ipc_response response = {
				.command = request->command,
				.string = (char *)ocre_container_get_image(container->handle),
			};
			ocred_server_respond(server, client, &response);
			return;
		}
		case OCRE_IPC_CONTAINER_IS_DETACHED:
			result = ocre_container_is_detached(container->handle);
			break;
		case OCRE_IPC_CONTAINER_PAUSE:
			result = ocre_container_pause(container->handle);
			break;
		case OCRE_IPC_CONTAINER_UNPAUSE:
			result = ocre_container_unpause(container->handle);
			break;
		case OCRE_IPC_CONTAINER_STOP:
			result = ocre_container_stop(container->handle);
			break;
		case OCRE_IPC_CONTAINER_KILL:
			result = ocre_container_kill(container->handle);
			break;
		default:
			ocred_server_respond_result(server, client, request->command, OCRE_IPC_ERROR_COMMAND, 0);
			return;
	}

	ocred_server_respond_result(server, client, request->command, OCRE_IPC_OK, result);
}

void ocred_handle_request(struct server *server, struct client *client, const struct ocre_ipc_request *request)
{
	if (server->verbose) {
		fprintf(stderr, "Request: command=%u id=%s\n", request->command, request->id ? request->id : "(none)");
	}

	switch (request->command) {
		case OCRE_IPC_CREATE_CONTAINER:
			handle_create_container(server, client, request);
			return;
		case OCRE_IPC_GET_CONTAINER_COUNT:
			ocred_server_respond_result(server, client, request->command, OCRE_IPC_OK,
						    ocre_context_get_container_count(server->context));
			return;
		case OCRE_IPC_GET_CONTAINERS:
			handle_get_containers(server, client, request);
			return;
		case OCRE_IPC_GET_WORKING_DIRECTORY:
			handle_get_working_directory(server, client, request);
			return;
		default:
			break;
	}

	struct container *container = ocred_container_find(server, request->id);
	if (!container) {
		ocred_server_respond_result(server, client, request->command, OCRE_IPC_ERROR_NOT_FOUND, 0);
		return;
	}

	handle_container_request(server, client, container, request);
}
