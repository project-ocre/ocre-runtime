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
#include <ocre/ipc/protocol.h>

#include "attach.h"
#include "connection.h"

/*
 * Implementation of the Ocre Library API that sends everything as requests to where the containers are. Check
 * connection.h. The structures below are only handles for the containers.
 */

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
	int references; /**< The context is one of them */
	struct ocre_container *next;
};

struct ocre_context {
	pthread_mutex_t mutex;
	struct connection *connection;
	char *working_directory; /**< Cached, as it never changes. NULL until needed. */
	struct ocre_container *containers;
};

/* Library functions, from library.h */

int ocre_initialize(const struct ocre_runtime_vtable *const vtable[])
{
	/* The runtime engines are where the containers run */

	(void)vtable;

	return 0;
}

void ocre_deinitialize(void)
{
}

struct ocre_context *ocre_create_context(const char *workdir)
{
	struct ocre_context *context = calloc(1, sizeof(struct ocre_context));
	if (!context) {
		fprintf(stderr, "Failed to allocate memory for context\n");
		return NULL;
	}

	context->connection = ocre_connection_open(workdir);
	if (!context->connection) {
		free(context);
		return NULL;
	}

	pthread_mutex_init(&context->mutex, NULL);

	return context;
}

/* The mutex must be locked, if somebody else could still use the handle */
static void release_container(struct ocre_container *container)
{
	struct image *image, *tmp;

	if (--container->references) {
		return;
	}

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

	/* Only the handles are destroyed. The containers are still there. */

	LL_FOREACH_SAFE(context->containers, container, tmp)
	{
		LL_DELETE(context->containers, container);
		release_container(container);
	}

	pthread_mutex_destroy(&context->mutex);
	ocre_connection_close(context->connection);
	free(context->working_directory);
	free(context);

	return 0;
}

/* Helpers */

/* To ask for a container that does not exist is not an error, because it can be removed at any moment. The result tells
 * this to the caller.
 */
static bool is_expected(const struct ocre_ipc_request *request, const struct ocre_ipc_response *response)
{
	return response->error == OCRE_IPC_ERROR_NOT_FOUND &&
	       (request->command == OCRE_IPC_GET_CONTAINER || request->command == OCRE_IPC_CONTAINER_GET_STATUS ||
		request->command == OCRE_IPC_CONTAINER_GET_IMAGE || request->command == OCRE_IPC_CONTAINER_IS_DETACHED);
}

/* Tell the user why something has failed. This comes from the daemon, so nothing strange goes to the terminal. */
static void print_messages(const char *messages)
{
	for (; *messages; messages++) {
		const unsigned char c = *messages;

		fputc((c < ' ' && c != '\n') || c == 0x7f ? '?' : c, stderr);
	}
}

/* Send a request. Returns zero only if it was served. */
static int call_with_fds(const struct ocre_context *context, const struct ocre_ipc_request *request, const int *fds,
			 size_t fd_count, struct ocre_ipc_response *response)
{
	if (ocre_connection_call(context->connection, request, fds, fd_count, response)) {
		/* It can be partially filled */

		ocre_ipc_response_clear(response);
		return -1;
	}

	if (response->error) {
		if (response->string) {
			print_messages(response->string);
		} else if (!is_expected(request, response)) {
			fprintf(stderr, "Error: %s\n", ocre_ipc_strerror(response->error));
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
	container->references = 1;

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		container->stdio[i] = i;
	}

	LL_APPEND(context->containers, container);

	return container;
}

/* Context functions, from context.h */

struct ocre_container *ocre_context_create_container(struct ocre_context *context, const char *image,
						     const char *container_id, bool detached,
						     const struct ocre_container_args *arguments)
{
	static const struct ocre_container_args none = {0};
	struct ocre_ipc_response response;

	if (!context) {
		return NULL;
	}

	arguments = arguments ? arguments : &none;

	/* The request is not modified, so it is safe to remove the const */

	const struct ocre_ipc_request request = {
		.command = OCRE_IPC_CREATE_CONTAINER,
		.id = (char *)container_id,
		.image = (char *)image,
		.runtime = (char *)arguments->runtime,
		.detached = detached,
		.auto_remove = arguments->auto_remove,
		.interactive = arguments->interactive,
		.restart = (char *)arguments->restart,
		.argv = (char **)arguments->argv,
		.envp = (char **)arguments->envp,
		.capabilities = (char **)arguments->capabilities,
		.mounts = (char **)arguments->mounts,
		.devices = (char **)arguments->devices,
	};

	if (call_with_fds(context, &request, NULL, 0, &response)) {
		return NULL;
	}

	struct ocre_container *container = NULL;

	if (!response.string) {
		fprintf(stderr, "Invalid response: missing container ID\n");
		goto finish;
	}

	pthread_mutex_lock(&context->mutex);

	container = get_handle_locked(context, response.string);
	if (container) {
		const int stdio[OCRE_IPC_STDIO_COUNT] = {arguments->stdin_fd, arguments->stdout_fd,
							 arguments->stderr_fd};

		/* These are only sent when the container starts */

		for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
			container->stdio[i] = stdio[i] <= 0 ? i : stdio[i];
			container->explicit_stdio[i] = stdio[i] > 0;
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

/* The handle could already be freed, so this only compares the pointers */
static bool has_handle_locked(const struct ocre_context *context, const struct ocre_container *container)
{
	const struct ocre_container *elt;

	LL_FOREACH(context->containers, elt)
	{
		if (elt == container) {
			return true;
		}
	}

	return false;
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

	int rc = has_handle_locked(context, container) ? call_simple(context, OCRE_IPC_REMOVE_CONTAINER, container, -1)
						       : -1;
	if (!rc) {
		LL_DELETE(context->containers, container);
		release_container(container);
	}

	pthread_mutex_unlock(&context->mutex);

	return rc;
}

int ocre_context_hold_container(struct ocre_context *context, struct ocre_container *container)
{
	if (!context || !container) {
		return -1;
	}

	pthread_mutex_lock(&context->mutex);

	const bool found = has_handle_locked(context, container);
	if (found) {
		container->references++;
	}

	pthread_mutex_unlock(&context->mutex);

	return found ? 0 : -1;
}

void ocre_container_release(struct ocre_container *container)
{
	if (!container) {
		return;
	}

	pthread_mutex_t *mutex = &container->context->mutex;

	pthread_mutex_lock(mutex);
	release_container(container);
	pthread_mutex_unlock(mutex);
}

static int remove_by_name(const struct ocre_context *context, uint32_t command, const char *name)
{
	struct ocre_ipc_response response;

	if (!context || !name) {
		return -1;
	}

	const struct ocre_ipc_request request = {.command = command, .id = (char *)name};

	if (call_with_fds(context, &request, NULL, 0, &response)) {
		return -1;
	}

	const int ret = response.result;

	ocre_ipc_response_clear(&response);

	return ret;
}

int ocre_context_remove_volume(struct ocre_context *context, const char *name)
{
	return remove_by_name(context, OCRE_IPC_REMOVE_VOLUME, name);
}

int ocre_context_remove_image(struct ocre_context *context, const char *name)
{
	return remove_by_name(context, OCRE_IPC_REMOVE_IMAGE, name);
}

int ocre_context_pull_image(struct ocre_context *context, const char *url, const char *name, int messages_fd)
{
	struct ocre_ipc_response response;

	if (!context || !url || !name) {
		return -1;
	}

	/* Only the last one is used. If it is closed, there are no messages. */

	const struct ocre_ipc_request request = {
		.command = OCRE_IPC_PULL_IMAGE, .id = (char *)name, .url = (char *)url};
	const int fds[OCRE_IPC_STDIO_COUNT] = {messages_fd, messages_fd, messages_fd};
	const size_t fd_count = fcntl(messages_fd, F_GETFD) < 0 ? 0 : OCRE_IPC_STDIO_COUNT;

	if (call_with_fds(context, &request, fds, fd_count, &response)) {
		return -1;
	}

	const int ret = response.result;

	ocre_ipc_response_clear(&response);

	return ret;
}

/* Everything here is shown to the user, so do not trust it */
static bool parse_image(char *const *strings, struct ocre_image *image)
{
	char *end;

	for (int i = 0; i < OCRE_IPC_IMAGE_STRINGS; i++) {
		if (!strings[i]) {
			return false;
		}
	}

	image->name = strings[0];
	image->size = strtoull(strings[1], &end, 10);
	image->sha256 = strings[2];

	return ocre_is_valid_name(image->name) && strings[1][0] >= '0' && strings[1][0] <= '9' && *end == '\0' &&
	       strspn(image->sha256, "0123456789abcdef") == strlen(image->sha256);
}

int ocre_context_get_images(struct ocre_context *context, const char *name,
			    void (*callback)(void *arg, const struct ocre_image *image), void *arg)
{
	struct ocre_image image;
	struct ocre_ipc_response response;
	const struct ocre_ipc_request request = {.command = OCRE_IPC_GET_IMAGES, .id = (char *)name};

	if (!context || !callback || call_with_fds(context, &request, NULL, 0, &response)) {
		return -1;
	}

	int ret = response.result < 0 ? -1 : 0;

	for (char **strings = response.strings; !ret && strings && *strings; strings += OCRE_IPC_IMAGE_STRINGS) {
		if (!parse_image(strings, &image)) {
			fprintf(stderr, "Invalid response: invalid image\n");
			ret = -1;
			break;
		}

		callback(arg, &image);
	}

	ocre_ipc_response_clear(&response);

	return ret;
}

int ocre_context_get_volumes(struct ocre_context *context, void (*callback)(void *arg, const char *name), void *arg)
{
	struct ocre_ipc_response response;
	const struct ocre_ipc_request request = {.command = OCRE_IPC_GET_VOLUMES};

	if (!context || !callback || call_with_fds(context, &request, NULL, 0, &response)) {
		return -1;
	}

	int ret = response.result < 0 ? -1 : 0;

	for (char **name = response.strings; !ret && name && *name; name++) {
		if (!ocre_is_valid_name(*name)) {
			fprintf(stderr, "Invalid response: invalid volume\n");
			ret = -1;
			break;
		}

		callback(arg, *name);
	}

	ocre_ipc_response_clear(&response);

	return ret;
}

int ocre_context_get_container_count(struct ocre_context *context)
{
	if (!context) {
		return -1;
	}

	return call_simple(context, OCRE_IPC_GET_CONTAINER_COUNT, NULL, -1);
}

/* Returns 1 if there is no such container, or not anymore */
static int get_info(struct ocre_context *context, const char *id,
		    void (*callback)(void *arg, const struct ocre_container_info *info), void *arg)
{
	pthread_mutex_lock(&context->mutex);

	struct ocre_container *container = get_handle_locked(context, id);
	if (container) {
		container->references++;
	}

	pthread_mutex_unlock(&context->mutex);

	if (!container) {
		return -1;
	}

	const struct ocre_container_info info = {
		.id = id,
		.image = ocre_container_get_image(container),
		.status = ocre_container_get_status(container),
		.detached = ocre_container_is_detached(container),
	};

	const bool exists = info.image && info.status != OCRE_CONTAINER_STATUS_UNKNOWN;

	if (exists) {
		callback(arg, &info);
	}

	ocre_container_release(container);

	return exists ? 0 : 1;
}

int ocre_context_get_containers(struct ocre_context *context, const char *id,
				void (*callback)(void *arg, const struct ocre_container_info *info), void *arg)
{
	int ret = 0;
	struct ocre_ipc_response response;
	const struct ocre_ipc_request request = {.command = OCRE_IPC_GET_CONTAINERS, .max_size = INT32_MAX};

	if (!context || !callback) {
		return -1;
	}

	if (id) {
		return get_info(context, id, callback, arg) ? -1 : 0;
	}

	if (call_with_fds(context, &request, NULL, 0, &response)) {
		return -1;
	}

	/* One that was removed in the meantime is not a failure */

	for (char **name = response.strings; !ret && name && *name; name++) {
		ret = get_info(context, *name, callback, arg) < 0 ? -1 : 0;
	}

	ocre_ipc_response_clear(&response);

	return ret;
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

/* It is not possible to send a closed file descriptor, so use /dev/null instead. This is common if we are run by
 * another daemon. The caller has to close null_fd if it is not negative.
 */
static int replace_closed_fds(int fds[OCRE_IPC_STDIO_COUNT], int *null_fd)
{
	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		if (fcntl(fds[i], F_GETFD) >= 0) {
			continue;
		}

		if (*null_fd < 0) {
			*null_fd = open("/dev/null", O_RDWR | O_CLOEXEC);
		}

		if (*null_fd < 0) {
			perror("open /dev/null");
			return -1;
		}

		fds[i] = *null_fd;
	}

	return 0;
}

int ocre_container_start(struct ocre_container *container)
{
	return ocre_container_start_and_wait(container, NULL);
}

int ocre_container_start_and_wait(struct ocre_container *container, int *status)
{
	int ret = -1;
	int null_fd = -1;
	int fds[OCRE_IPC_STDIO_COUNT];
	struct ocre_ipc_response response;

	if (!container) {
		return -1;
	}

	if (status) {
		*status = 0;
	}

	struct ocre_ipc_request request = {.command = OCRE_IPC_CONTAINER_START, .id = container->id};

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		request.explicit_stdio[i] = container->explicit_stdio[i];
		fds[i] = container->stdio[i];
	}

	if (!replace_closed_fds(fds, &null_fd) &&
	    !call_with_fds(container->context, &request, fds, OCRE_IPC_STDIO_COUNT, &response)) {
		/* A container that is not detached has ended, and this is its exit status */

		ret = response.result < 0 ? -1 : 0;

		if (!ret && status) {
			*status = response.result;
		}

		if (ret && response.string) {
			print_messages(response.string);
		}

		ocre_ipc_response_clear(&response);
	}

	if (null_fd >= 0) {
		close(null_fd);
	}

	/* These were only for this time */

	ocre_container_set_foreground(container, -1, -1);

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

static int control(const struct ocre_container *container, uint32_t command, const char *operation)
{
	int rc = container ? call_simple(container->context, command, container, -1) : -1;

	/* The details are in the log of whoever runs the container */

	if (rc && container) {
		fprintf(stderr,
			"Failed to %s container '%s'. It is not running, or its runtime engine does not support it.\n",
			operation, container->id);
	}

	return rc;
}

int ocre_container_pause(struct ocre_container *container)
{
	return control(container, OCRE_IPC_CONTAINER_PAUSE, "pause");
}

int ocre_container_unpause(struct ocre_container *container)
{
	return control(container, OCRE_IPC_CONTAINER_UNPAUSE, "unpause");
}

int ocre_container_stop(struct ocre_container *container)
{
	return control(container, OCRE_IPC_CONTAINER_STOP, "stop");
}

int ocre_container_kill(struct ocre_container *container)
{
	return control(container, OCRE_IPC_CONTAINER_KILL, "kill");
}

int ocre_container_logs(struct ocre_container *container, bool follow, int stdin_fd, int stdout_fd, int stderr_fd)
{
	int ret = -1;

	(void)stdin_fd;

	if (!container || !ocre_context_get_container_by_id(container->context, container->id)) {
		return -1;
	}

	/* Only who runs the containers is sure to have the permission to read the log. The first one is not used. */

	int null_fd = -1;
	int fds[OCRE_IPC_STDIO_COUNT] = {stdout_fd, stdout_fd, stderr_fd};

	if (!replace_closed_fds(fds, &null_fd)) {
		struct ocre_ipc_response response;
		const struct ocre_ipc_request request = {
			.command = OCRE_IPC_CONTAINER_LOGS, .id = container->id, .follow = follow};

		if (!call_with_fds(container->context, &request, fds, OCRE_IPC_STDIO_COUNT, &response)) {
			ret = response.result;
			ocre_ipc_response_clear(&response);
		}
	}

	if (null_fd >= 0) {
		close(null_fd);
	}

	return ret;
}

static void interrupt(void *arg)
{
	ocre_container_kill(arg);
}

int ocre_container_attach(struct ocre_container *container, int stdin_fd, int stdout_fd, int stderr_fd,
			  const char *detach_keys)
{
	int ret = -1;
	int pairs[OCRE_IPC_STDIO_COUNT][2] = {{-1, -1}, {-1, -1}, {-1, -1}};
	struct ocre_ipc_response response;
	struct ocre_attach attach = {
		.user = {stdin_fd, stdout_fd, stderr_fd},
		.interrupt = interrupt,
		.arg = container,
	};

	if (!container) {
		return -1;
	}

	if (ocre_util_detach_keys_parse(&attach.keys, detach_keys)) {
		fprintf(stderr, "Invalid keys '%s'. They are for example 'ctrl-x,d'\n", detach_keys);
		return -1;
	}

	/* The first of each pair is the end to read from */

	if (pipe2(pairs[0], O_CLOEXEC) || pipe2(pairs[1], O_CLOEXEC) || pipe2(pairs[2], O_CLOEXEC)) {
		perror("pipe2");
		goto finish;
	}

	const struct ocre_ipc_request request = {.command = OCRE_IPC_CONTAINER_ATTACH, .id = container->id};
	const int fds[] = {pairs[0][0], pairs[1][1], pairs[2][1]};

	if (call_with_fds(container->context, &request, fds, OCRE_IPC_STDIO_COUNT, &response)) {
		goto finish;
	}

	const int32_t result = response.result;
	ocre_ipc_response_clear(&response);

	if (result < 0) {
		fprintf(stderr, "Container '%s' is not running, or too many are attached to it\n", container->id);
		goto finish;
	}

	/* The container has its own copies. Without this, we would never know that it closed them. */

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		const int ours = i == 0 ? 1 : 0;

		attach.container[i] = pairs[i][ours];
		pairs[i][ours] = -1;
		close(pairs[i][!ours]);
		pairs[i][!ours] = -1;
	}

	attach.has_input = result > 0;

	ret = ocre_attach_run(&attach);

finish:
	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		for (int j = 0; j < 2; j++) {
			if (pairs[i][j] >= 0) {
				close(pairs[i][j]);
			}
		}
	}

	return ret;
}

int ocre_container_set_foreground(struct ocre_container *container, int stdout_fd, int stderr_fd)
{
	if (!container) {
		return -1;
	}

	/* What was chosen when the container was created has priority */

	if (!container->explicit_stdio[1]) {
		container->stdio[1] = stdout_fd < 0 ? STDOUT_FILENO : stdout_fd;
	}

	if (!container->explicit_stdio[2]) {
		container->stdio[2] = stderr_fd < 0 ? STDERR_FILENO : stderr_fd;
	}

	return 0;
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
