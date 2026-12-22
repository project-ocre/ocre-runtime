/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <fcntl.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <uthash/utlist.h>

#include <ocre/ocre.h>
#include <ocre/output.h>
#include <ocre/ipc/transport.h>

/*
 * Implementation of the Ocre Library API that forwards everything to the daemon.
 *
 * The containers and their state live in the daemon. The structures below are only handles for them.
 */

/** Environment variable with the path of the control socket */
#define SOCKET_PATH_ENV "OCRE_SOCKET"

struct image {
	char *name;
	struct image *next;
};

struct ocre_container {
	struct ocre_context *context;
	char *id;
	struct image *images; /**< Owns the strings returned to the user. NULL until needed. */
	int stdio[OCRE_IPC_STDIO_COUNT];
	bool explicit_stdio[OCRE_IPC_STDIO_COUNT];
	struct ocre_container *next;
};

struct ocre_context {
	pthread_mutex_t mutex;
	char *socket_path;
	char *working_directory; /**< Cached, as it never changes. NULL until needed. */
	struct ocre_container *containers;
};

/* Library functions, from library.h */

int ocre_initialize(const struct ocre_runtime_vtable *const vtable[])
{
	/* The runtimes are in the daemon */

	(void)vtable;

	return 0;
}

void ocre_deinitialize(void)
{
}

struct ocre_context *ocre_create_context(const char *workdir)
{
	/* The working directory is set by the daemon */

	(void)workdir;

	const char *socket_path = getenv(SOCKET_PATH_ENV);
	if (!socket_path || socket_path[0] == '\0') {
		socket_path = OCRE_IPC_DEFAULT_SOCKET_PATH;
	}

	struct ocre_context *context = calloc(1, sizeof(struct ocre_context));
	if (!context) {
		fprintf(stderr, "Failed to allocate memory for context\n");
		return NULL;
	}

	context->socket_path = strdup(socket_path);
	if (!context->socket_path) {
		fprintf(stderr, "Failed to allocate memory for socket path\n");
		free(context);
		return NULL;
	}

	pthread_mutex_init(&context->mutex, NULL);

	return context;
}

static void free_container(struct ocre_container *container)
{
	struct image *image, *tmp;

	LL_FOREACH_SAFE(container->images, image, tmp)
	{
		free(image->name);
		free(image);
	}

	free(container->id);
	free(container);
}

int ocre_destroy_context(struct ocre_context *context)
{
	struct ocre_container *container, *tmp;

	if (!context) {
		return -1;
	}

	/* Only the handles are destroyed. The containers are still in the daemon. */

	LL_FOREACH_SAFE(context->containers, container, tmp)
	{
		LL_DELETE(context->containers, container);
		free_container(container);
	}

	pthread_mutex_destroy(&context->mutex);
	free(context->socket_path);
	free(context->working_directory);
	free(context);

	return 0;
}

/* Helpers */

/* Send a request to the daemon. Returns zero only if the daemon was able to serve it. */
static int call_with_fds(const struct ocre_context *context, const struct ocre_ipc_request *request, const int *fds,
			 size_t fd_count, struct ocre_ipc_response *response)
{
	/* Set by the -v option of the command line */

	const char *env = getenv("OCRE_VERBOSE");
	bool verbose = env && env[0] != '\0';

	if (verbose) {
		fprintf(stderr, "Request to '%s': %s (id=%s)\n", context->socket_path,
			ocre_ipc_strcommand(request->command), request->id ? request->id : "none");
	}

	int rc = ocre_ipc_call(context->socket_path, request, fds, fd_count, response);

	if (verbose && !rc) {
		fprintf(stderr, "Response: %s (result=%d)\n", ocre_ipc_strerror(response->error), response->result);
	}

	if (rc) {
		/* It can be partially filled */

		ocre_ipc_response_clear(response);
		return -1;
	}

	if (response->error) {
		/* Checking if a container exists is a normal use case */

		if (request->command != OCRE_IPC_GET_CONTAINER || response->error != OCRE_IPC_ERROR_NOT_FOUND) {
			fprintf(stderr, "Error from the daemon: %s\n", ocre_ipc_strerror(response->error));
		}

		ocre_ipc_response_clear(response);
		return -1;
	}

	return 0;
}

/* Send a request that has no parameters but the container ID, and only returns a number */
static int call_simple(const struct ocre_context *context, uint32_t command, const struct ocre_container *container,
		       int error_result)
{
	struct ocre_ipc_response response;
	const struct ocre_ipc_request request = {.command = command, .id = container ? container->id : NULL};

	if (call_with_fds(context, &request, NULL, 0, &response)) {
		return error_result;
	}

	int result = response.result;

	ocre_ipc_response_clear(&response);

	return result;
}

/* Send a request that has no parameters but the container ID, and only returns a string */
static char *call_string(const struct ocre_context *context, uint32_t command, const struct ocre_container *container)
{
	struct ocre_ipc_response response;
	const struct ocre_ipc_request request = {.command = command, .id = container ? container->id : NULL};

	if (call_with_fds(context, &request, NULL, 0, &response)) {
		return NULL;
	}

	char *string = response.string;
	response.string = NULL;

	ocre_ipc_response_clear(&response);

	return string;
}

/* Get the handle for a container, or create it if needed. So there is always a single handle for each container. */
static struct ocre_container *get_handle_locked(struct ocre_context *context, const char *id)
{
	struct ocre_container *container;

	LL_FOREACH(context->containers, container)
	{
		if (!strcmp(container->id, id)) {
			return container;
		}
	}

	container = calloc(1, sizeof(struct ocre_container));
	if (!container) {
		fprintf(stderr, "Failed to allocate memory for container\n");
		return NULL;
	}

	container->id = strdup(id);
	if (!container->id) {
		fprintf(stderr, "Failed to allocate memory for container ID\n");
		free(container);
		return NULL;
	}

	container->context = context;

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		container->stdio[i] = i;
	}

	LL_APPEND(context->containers, container);

	return container;
}

/* Context functions, from context.h */

struct ocre_container *ocre_context_create_container(struct ocre_context *context, const char *image,
						     const char *const runtime, const char *container_id, bool detached,
						     bool auto_remove, const struct ocre_container_args *arguments,
						     int stdin_fd, int stdout_fd, int stderr_fd)
{
	struct ocre_ipc_response response;

	if (!context) {
		return NULL;
	}

	/* The request is not modified, so it is safe to remove the const */

	const struct ocre_ipc_request request = {
		.command = OCRE_IPC_CREATE_CONTAINER,
		.id = (char *)container_id,
		.image = (char *)image,
		.runtime = (char *)runtime,
		.detached = detached,
		.auto_remove = auto_remove,
		.argv = arguments ? (char **)arguments->argv : NULL,
		.envp = arguments ? (char **)arguments->envp : NULL,
		.capabilities = arguments ? (char **)arguments->capabilities : NULL,
		.mounts = arguments ? (char **)arguments->mounts : NULL,
	};

	if (call_with_fds(context, &request, NULL, 0, &response)) {
		return NULL;
	}

	struct ocre_container *container = NULL;

	if (!response.string) {
		fprintf(stderr, "Invalid response from the daemon: missing container ID\n");
		goto finish;
	}

	pthread_mutex_lock(&context->mutex);

	container = get_handle_locked(context, response.string);
	if (container) {
		const int stdio[OCRE_IPC_STDIO_COUNT] = {stdin_fd, stdout_fd, stderr_fd};

		/* The daemon only gets these when the container starts */

		for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
			container->stdio[i] = stdio[i] < 0 ? i : stdio[i];
			container->explicit_stdio[i] = stdio[i] >= 0;
		}
	}

	pthread_mutex_unlock(&context->mutex);

finish:
	ocre_ipc_response_clear(&response);

	return container;
}

struct ocre_container *ocre_context_get_container_by_id(struct ocre_context *context, const char *id)
{
	struct ocre_ipc_response response;

	if (!context || !id) {
		return NULL;
	}

	const struct ocre_ipc_request request = {.command = OCRE_IPC_GET_CONTAINER, .id = (char *)id};

	if (call_with_fds(context, &request, NULL, 0, &response)) {
		return NULL;
	}

	ocre_ipc_response_clear(&response);

	pthread_mutex_lock(&context->mutex);

	struct ocre_container *container = get_handle_locked(context, id);

	pthread_mutex_unlock(&context->mutex);

	return container;
}

int ocre_context_remove_container(struct ocre_context *context, struct ocre_container *container)
{
	if (!context || !container) {
		return -1;
	}

	/* Keep it locked during the call. Otherwise, another thread could create a container with the same ID and get
	 * this handle, just before we free it.
	 */

	pthread_mutex_lock(&context->mutex);

	/* It would be freed while it is still in the list of the other context */

	const struct ocre_container *elt;
	LL_FOREACH(context->containers, elt)
	{
		if (elt == container) {
			break;
		}
	}

	int rc = elt ? call_simple(context, OCRE_IPC_REMOVE_CONTAINER, container, -1) : -1;
	if (!rc) {
		LL_DELETE(context->containers, container);
		free_container(container);
	}

	pthread_mutex_unlock(&context->mutex);

	return rc;
}

int ocre_context_get_container_count(struct ocre_context *context)
{
	if (!context) {
		return -1;
	}

	return call_simple(context, OCRE_IPC_GET_CONTAINER_COUNT, NULL, -1);
}

int ocre_context_get_containers(struct ocre_context *context, struct ocre_container **containers, int max_size)
{
	struct ocre_ipc_response response;

	if (!context || !containers) {
		return -1;
	}

	const struct ocre_ipc_request request = {.command = OCRE_IPC_GET_CONTAINERS, .max_size = max_size};

	if (call_with_fds(context, &request, NULL, 0, &response)) {
		return -1;
	}

	int count = 0;

	pthread_mutex_lock(&context->mutex);

	for (char **id = response.strings; id && *id && count < max_size; id++) {
		containers[count] = get_handle_locked(context, *id);
		if (!containers[count]) {
			count = -1;
			break;
		}

		count++;
	}

	pthread_mutex_unlock(&context->mutex);

	ocre_ipc_response_clear(&response);

	return count;
}

const char *ocre_context_get_working_directory(const struct ocre_context *context)
{
	if (!context) {
		return NULL;
	}

	/* Same as in the library, the context is only const for the user */

	struct ocre_context *mutable_context = (struct ocre_context *)context;

	pthread_mutex_lock(&mutable_context->mutex);

	if (!mutable_context->working_directory) {
		mutable_context->working_directory = call_string(context, OCRE_IPC_GET_WORKING_DIRECTORY, NULL);
	}

	pthread_mutex_unlock(&mutable_context->mutex);

	return context->working_directory;
}

/* Container functions, from container.h */

int ocre_container_start(struct ocre_container *container)
{
	int ret = -1;
	int null_fd = -1;
	int fds[OCRE_IPC_STDIO_COUNT];
	struct ocre_ipc_response response;

	if (!container) {
		return -1;
	}

	struct ocre_ipc_request request = {.command = OCRE_IPC_CONTAINER_START, .id = container->id};

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		request.explicit_stdio[i] = container->explicit_stdio[i];
		fds[i] = container->stdio[i];

		/* It is not possible to send a closed file descriptor. This is common if we are run by another daemon.
		 */

		if (fcntl(fds[i], F_GETFD) < 0) {
			if (null_fd < 0) {
				null_fd = open("/dev/null", O_RDWR | O_CLOEXEC);
			}
			if (null_fd < 0) {
				perror("open /dev/null");
				return -1;
			}
			fds[i] = null_fd;
		}
	}

	if (!call_with_fds(container->context, &request, fds, OCRE_IPC_STDIO_COUNT, &response)) {
		ret = response.result;
		ocre_ipc_response_clear(&response);
	}

	if (null_fd >= 0) {
		close(null_fd);
	}

	return ret;
}

ocre_container_status_t ocre_container_get_status(struct ocre_container *container)
{
	if (!container) {
		return OCRE_CONTAINER_STATUS_UNKNOWN;
	}

	return call_simple(container->context, OCRE_IPC_CONTAINER_GET_STATUS, container, OCRE_CONTAINER_STATUS_UNKNOWN);
}

const char *ocre_container_get_id(const struct ocre_container *container)
{
	return container ? container->id : NULL;
}

const char *ocre_container_get_image(const struct ocre_container *container)
{
	if (!container) {
		return NULL;
	}

	struct ocre_container *mutable_container = (struct ocre_container *)container;

	pthread_mutex_lock(&container->context->mutex);

	/* Always ask, because another client could have replaced the container by another one with the same ID. But the
	 * strings that were already returned must be valid until the handle is destroyed.
	 */

	struct image *image = NULL;
	char *name = call_string(container->context, OCRE_IPC_CONTAINER_GET_IMAGE, container);

	if (name) {
		LL_FOREACH(container->images, image)
		{
			if (!strcmp(image->name, name)) {
				break;
			}
		}

		if (!image && (image = malloc(sizeof(*image)))) {
			image->name = name;
			LL_PREPEND(mutable_container->images, image);
		} else {
			free(name);
		}
	}

	pthread_mutex_unlock(&container->context->mutex);

	return image ? image->name : NULL;
}

bool ocre_container_is_detached(struct ocre_container *container)
{
	if (!container) {
		return false;
	}

	return call_simple(container->context, OCRE_IPC_CONTAINER_IS_DETACHED, container, false);
}

int ocre_container_pause(struct ocre_container *container)
{
	return container ? call_simple(container->context, OCRE_IPC_CONTAINER_PAUSE, container, -1) : -1;
}

int ocre_container_unpause(struct ocre_container *container)
{
	return container ? call_simple(container->context, OCRE_IPC_CONTAINER_UNPAUSE, container, -1) : -1;
}

int ocre_container_stop(struct ocre_container *container)
{
	return container ? call_simple(container->context, OCRE_IPC_CONTAINER_STOP, container, -1) : -1;
}

int ocre_container_kill(struct ocre_container *container)
{
	return container ? call_simple(container->context, OCRE_IPC_CONTAINER_KILL, container, -1) : -1;
}

static bool is_running(void *arg)
{
	struct ocre_container *container = arg;

	/* It could be gone, if it is automatically removed. This is not an error. */

	return ocre_context_get_container_by_id(container->context, container->id) &&
	       ocre_container_get_status(container) == OCRE_CONTAINER_STATUS_RUNNING;
}

int ocre_container_logs(struct ocre_container *container, bool follow, int stdout_fd, int stderr_fd)
{
	char *dir;

	if (!container || !ocre_context_get_container_by_id(container->context, container->id)) {
		return -1;
	}

	/* The client is always in the same host as the daemon, so it can read the log by itself. Then a slow client
	 * does not disturb the daemon.
	 */

	const char *workdir = ocre_context_get_working_directory(container->context);
	if (!workdir || asprintf(&dir, "%s/containers/%s", workdir, container->id) < 0) {
		return -1;
	}

	int rc = ocre_output_print(dir, follow, stdout_fd, stderr_fd, is_running, container);

	free(dir);

	return rc;
}

int ocre_container_wait(struct ocre_container *container, int *status)
{
	struct ocre_ipc_response response;

	if (!container) {
		return -1;
	}

	const struct ocre_ipc_request request = {.command = OCRE_IPC_CONTAINER_WAIT, .id = container->id};

	if (call_with_fds(container->context, &request, NULL, 0, &response)) {
		return -1;
	}

	if (status) {
		*status = response.result;
	}

	ocre_ipc_response_clear(&response);

	return 0;
}
