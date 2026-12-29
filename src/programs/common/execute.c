/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "../../ocre/container.h"
#include "../../ocre/container_config.h"
#include "../../ocre/ocre.h"
#include "answer.h"
#include "execute.h"

/* The next functions tell in the error if they have failed. It is empty before. */

static void create(struct ocre_context *context, const struct ocre_ipc_message *request,
		   struct ocre_ipc_message *answer, struct ocre_error *error)
{
	struct ocre_container *container = NULL;
	struct ocre_container_config config;

	/* The fields are the ones of the file with the settings, and the ID, which is ignored there */

	if (ocre_container_config_decode(request->fields, request->size, &config)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to read the settings of the container: %s",
			       strerror(errno));
	} else {
		const struct ocre_container_args args = {
			.runtime = config.runtime,
			.argv = (const char **)config.argv,
			.envp = (const char **)config.envp,
			.capabilities = (const char **)config.capabilities,
			.mounts = (const char **)config.mounts,
			.devices = (const char **)config.devices,
			.restart = config.restart,
			.auto_remove = config.auto_remove,
			.interactive = config.interactive,
			.stdin_fd = -1,
			.stdout_fd = -1,
			.stderr_fd = -1,
		};

		container = ocre_context_create_container(context, config.image, ocre_ipc_get(request, "id"),
							  config.detached, &args, error);
	}

	ocre_container_config_clear(&config);

	if (!container) {
		return;
	}

	/* Somebody else can already see it in the list, and remove it */

	if (ocre_context_hold_container(context, container)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The container was removed before it could be used");
	} else {
		ocre_ipc_add(answer, "id", ocre_container_get_id(container));
		ocre_container_release(container);
	}
}

/* The files that the client has chosen belong to the container, also if the client does not wait for it anymore */
static int set_files(const struct ocred_execution *execution, struct ocre_container *container,
		     const struct ocre_ipc_message *request, struct ocre_error *error)
{
	static const char *const names[OCRE_IPC_STDIO_COUNT] = {"direct_stdin", "direct_stdout", "direct_stderr"};
	int files[OCRE_IPC_STDIO_COUNT];
	bool any = false;

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		files[i] = ocre_ipc_get(request, names[i]) ? execution->fds[i] : -1;
		any = any || files[i] >= 0;
	}

	return any ? ocre_container_set_files(container, files, error) : 0;
}

static void start(const struct ocred_execution *execution, struct ocre_container *container,
		  const struct ocre_ipc_message *request, struct ocre_ipc_message *answer, struct ocre_error *error)
{
	int exit_status;
	const bool keep = ocre_ipc_get(request, "keep");
	const ocre_container_status_t status = ocre_container_get_status(container);

	/* The files belong to who has started it. The library has the same text. */

	if (status == OCRE_CONTAINER_STATUS_RUNNING || status == OCRE_CONTAINER_STATUS_PAUSED) {
		ocre_error_set(error, OCRE_ERROR_IN_USE, "Container '%s' is %s", ocre_container_get_id(container),
			       status == OCRE_CONTAINER_STATUS_PAUSED ? "paused" : "already running");
		return;
	}

	if (set_files(execution, container, request, error)) {
		return;
	}

	if (ocre_container_is_detached(container)) {
		ocre_container_start(container, error);
		return;
	}

	ocre_container_set_foreground(container, execution->fds[STDOUT_FILENO], execution->fds[STDERR_FILENO]);
	execution->set_foreground(execution->arg, container, keep);

	/* Without "keep", the container ends if the user is gone, so this always gets its exit status */

	const int rc = ocre_container_start_and_wait(container, &exit_status, keep ? execution->input : -1, error);

	execution->set_foreground(execution->arg, NULL, false);

	if (!rc) {
		ocre_answer_add_exit_status(answer, exit_status);
	}
}

static void attach(const struct ocred_execution *execution, struct ocre_container *container,
		   const struct ocre_ipc_message *request, struct ocre_ipc_message *answer, struct ocre_error *error)
{
	/* Without a terminal, there are no keys */

	const char *keys = ocre_ipc_get(request, "terminal") ? ocre_ipc_get(request, "keys") : "";

	const int rc = ocre_container_attach(container, execution->input, execution->fds[STDOUT_FILENO],
					     execution->fds[STDERR_FILENO], keys, error);

	ocre_ipc_add(answer, "left", rc > 0 ? "1" : NULL);
}

/* Execute a request for one container */
static void call_container(const struct ocred_execution *execution, const struct ocre_ipc_message *request,
			   struct ocre_ipc_message *answer, struct ocre_error *error)
{
	int exit_status;
	const char *id = ocre_ipc_get(request, "id");
	struct ocre_container *container = ocre_context_get_container_by_id(execution->context, id, error);

	if (!container) {
		return;
	}

	/* Somebody else could remove it in the meantime */

	if (ocre_context_hold_container(execution->context, container)) {
		ocre_error_set(error, OCRE_ERROR_NOT_FOUND, "Container '%s' does not exist", id);
		return;
	}

	switch (request->request) {
		case OCRE_IPC_START:
			start(execution, container, request, answer, error);
			break;
		case OCRE_IPC_LOGS:
			ocre_container_logs(container, ocre_ipc_get(request, "follow"), execution->input,
					    execution->fds[STDOUT_FILENO], execution->fds[STDERR_FILENO], error);
			break;
		case OCRE_IPC_REMOVE:
			ocre_context_remove_container(execution->context, container, error);
			break;
		case OCRE_IPC_ATTACH:
			attach(execution, container, request, answer, error);
			break;
		case OCRE_IPC_WAIT:
			/* Otherwise it has failed, or nobody waits anymore */

			if (!ocre_container_wait(container, &exit_status, execution->input, error)) {
				ocre_answer_add_exit_status(answer, exit_status);
			}
			break;
		case OCRE_IPC_STOP:
			ocre_container_stop(container, error);
			break;
		case OCRE_IPC_KILL:
			ocre_container_kill(container, error);
			break;
		case OCRE_IPC_PAUSE:
			ocre_container_pause(container, error);
			break;
		default:
			ocre_container_unpause(container, error);
			break;
	}

	ocre_container_release(container);
}

static void add_container(void *arg, const struct ocre_container_info *info)
{
	ocre_answer_add_container(arg, info->id, info->image, info->status, info->detached);
}

void ocred_execute(const struct ocred_execution *execution, const struct ocre_ipc_message *request,
		   struct ocre_ipc_message *answer)
{
	struct ocre_error error = {0};
	struct ocre_context *context = execution->context;
	const char *id = ocre_ipc_get(request, "id");
	const char *name = ocre_ipc_get(request, "name");

	*answer = (struct ocre_ipc_message){0};

	switch (request->request) {
		case OCRE_IPC_INFO:
			ocre_ipc_add(answer, "version", ocre_build_configuration.version);
			ocre_ipc_add(answer, "workdir", ocre_context_get_working_directory(context));
			break;
		case OCRE_IPC_CONTAINERS:
			ocre_context_get_containers(context, id, add_container, answer, &error);
			break;
		case OCRE_IPC_CREATE:
			create(context, request, answer, &error);
			break;
		case OCRE_IPC_IMAGES:
			ocre_context_get_images(context, name, ocre_answer_add_image, answer, &error);
			break;
		case OCRE_IPC_VOLUMES:
			ocre_context_get_volumes(context, ocre_answer_add_volume, answer, &error);
			break;
		case OCRE_IPC_REMOVE_IMAGE:
			ocre_context_remove_image(context, name, &error);
			break;
		case OCRE_IPC_REMOVE_VOLUME:
			ocre_context_remove_volume(context, name, &error);
			break;
		case OCRE_IPC_PULL:
			ocre_context_pull_image(context, ocre_ipc_get(request, "url"), name,
						execution->fds[STDERR_FILENO], &error);
			break;
		default:
			call_container(execution, request, answer, &error);
			break;
	}

	/* If one of them has failed, there always is a reason */

	ocre_answer_set_error(answer, &error);
	ocre_error_clear(&error);
}
