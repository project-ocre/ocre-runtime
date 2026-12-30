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
#include <signal.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <uthash/utlist.h>

#include <ocre/ocre.h>
#include <ocre/ipc/protocol.h>
#include <ocre/platform/local.h>
#include <ocre/platform/terminal.h>

#include "../../../ocre/container_config.h"
#include "../../common/answer.h"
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
	bool detached;	      /**< When we have seen it the last time */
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

struct ocre_context *ocre_create_context(const char *workdir, struct ocre_error *error)
{
	if (error) {
		*error = (struct ocre_error){0};
	}

	struct ocre_context *context = calloc(1, sizeof(struct ocre_context));
	if (!context) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return NULL;
	}

	context->connection = ocre_connection_open(workdir, error);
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

/* Send a request with these files, or NULL. This clears the request. Something else can end the wait for the answer,
 * or NULL. Returns OCRE_IPC_OK only if it was served. Otherwise, the error is set, except if the wait was cancelled.
 * The caller always has to clear the answer, because it can also have something after a failure.
 */
static enum ocre_ipc_error exchange(const struct ocre_context *context, struct ocre_ipc_message *request,
				    const int *fds, struct ocre_ipc_wait *wait, struct ocre_ipc_message *answer,
				    struct ocre_error *error)
{
	enum ocre_ipc_error ret = OCRE_IPC_ERROR_FAILED;

	*answer = (struct ocre_ipc_message){0};

	if (request->failed) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
	} else if (!ocre_connection_call(context->connection, request, fds, wait, answer, error)) {
		if (answer->failed) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		} else {
			ret = answer->error;
			ocre_answer_get_error(answer, error);
		}
	}

	ocre_ipc_clear(request);

	return ret;
}

/* The same, but after a failure the answer is empty, so the caller only has to clear it after a success */
static enum ocre_ipc_error call(const struct ocre_context *context, struct ocre_ipc_message *request, const int *fds,
				struct ocre_ipc_wait *wait, struct ocre_ipc_message *answer, struct ocre_error *error)
{
	const enum ocre_ipc_error ret = exchange(context, request, fds, wait, answer, error);

	if (ret) {
		ocre_ipc_clear(answer);
	}

	return ret;
}

/* Send a request that only has one field, and an answer without any */
static enum ocre_ipc_error call_simple(const struct ocre_context *context, enum ocre_ipc_request type, const char *name,
				       const char *value, struct ocre_error *error)
{
	struct ocre_ipc_message answer;
	struct ocre_ipc_message request = {.request = type};

	ocre_ipc_add(&request, name, value);

	const enum ocre_ipc_error rc = call(context, &request, NULL, NULL, &answer, error);

	ocre_ipc_clear(&answer);

	return rc;
}

/* Read the next entry of a list. The first of the names is the one that begins each entry. Without another entry, its
 * value is NULL. Returns the last field of the entry, to continue from there.
 */
static const char *read_entry(const struct ocre_ipc_message *answer, const char *last, const char *const *names,
			      const char **values, size_t count)
{
	const char *field = last;

	memset(values, 0, count * sizeof(*values));

	while ((field = ocre_ipc_next(answer, field))) {
		for (size_t i = 0; i < count; i++) {
			const char *value = ocre_ipc_value(field, names[i]);

			if (value && i == 0 && values[0]) {
				return last;
			}

			values[i] = value ? value : values[i];
		}

		last = field;
	}

	return last;
}

static ocre_container_status_t parse_status(const char *name)
{
	int status = OCRE_CONTAINER_STATUS_ERROR;

	/* From the last one, because "error" is also the name of another one before it */

	while (status > OCRE_CONTAINER_STATUS_UNKNOWN && (!name || strcmp(name, ocre_answer_status_name(status)))) {
		status--;
	}

	return status;
}

/* The name of an image can have many characters, but nothing that changes something in a terminal */
static bool is_printable(const char *text)
{
	const char *c = text;

	while (c && *c > ' ' && *c < 0x7f) {
		c++;
	}

	return c && c != text && !*c;
}

/* Read the next container of an answer, after this field. Returns its last field. If this is NULL, the ID is also NULL
 * after the last container, but not if there is an invalid one. Only then the error is set.
 */
static const char *read_container(const struct ocre_ipc_message *answer, const char *last,
				  struct ocre_container_info *info, struct ocre_error *error)
{
	static const char *const names[] = {"id", "image", "status", "detached"};
	const char *values[4];

	last = read_entry(answer, last, names, values, 4);

	*info = (struct ocre_container_info){
		.id = values[0],
		.image = values[1],
		.status = parse_status(values[2]),
		.detached = values[3],
	};

	/* These are shown to the user, so do not trust them */

	if (info->id && (!ocre_is_valid_name(info->id) || !is_printable(info->image))) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Invalid answer: invalid container");
		return NULL;
	}

	return info->id ? last : NULL;
}

/* Get a container. Only on success, the caller has to clear the answer, which has the strings. */
static int get_container(const struct ocre_context *context, const char *id, struct ocre_ipc_message *answer,
			 struct ocre_container_info *info, struct ocre_error *error)
{
	struct ocre_ipc_message request = {.request = OCRE_IPC_CONTAINERS};

	ocre_ipc_add(&request, "id", id);

	if (call(context, &request, NULL, NULL, answer, error)) {
		return -1;
	}

	if (!read_container(answer, NULL, info, error)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Invalid answer: missing container");
		ocre_ipc_clear(answer);
		return -1;
	}

	return 0;
}

/* Get the handle for a container, or create it if needed. So there is always a single handle for each container. */
static struct ocre_container *get_handle_locked(struct ocre_context *context, const char *id, struct ocre_error *error)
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
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return NULL;
	}

	container->id = strdup(id);
	if (!container->id) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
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

/* It goes to the terminal, so do not trust it. An error replaces what does not belong there. */
static void show_warning(const char *warning, void (*show)(void *arg, const char *text), void *arg)
{
	struct ocre_error text = {0};

	if (warning) {
		ocre_error_set(&text, OCRE_ERROR_FAILED, "%s", warning);
		show(arg, text.text);
		ocre_error_clear(&text);
	}
}

struct ocre_container *ocre_context_create_container(struct ocre_context *context, const char *image,
						     const char *container_id, bool detached,
						     const struct ocre_container_args *arguments,
						     struct ocre_error *error)
{
	static const struct ocre_container_args none = {0};
	struct ocre_ipc_message answer;
	struct ocre_ipc_message request = {.request = OCRE_IPC_CREATE};

	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!context) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no context");
		return NULL;
	}

	arguments = arguments ? arguments : &none;

	/* The settings are only read */

	const struct ocre_container_config config = {
		.image = (char *)image,
		.runtime = (char *)arguments->runtime,
		.entrypoint = (char *)arguments->entrypoint,
		.detached = detached,
		.auto_remove = arguments->auto_remove,
		.interactive = arguments->interactive,
		.restart = (char *)arguments->restart,
		.argv = (char **)arguments->argv,
		.envp = (char **)arguments->envp,
		.capabilities = (char **)arguments->capabilities,
		.mounts = (char **)arguments->mounts,
		.devices = (char **)arguments->devices,
		.no_needs = (char **)arguments->no_needs,
	};

	request.fields = ocre_container_config_encode(&config, &request.size);
	request.failed = !request.fields;
	ocre_ipc_add(&request, "id", container_id);

	if (call(context, &request, NULL, NULL, &answer, error)) {
		return NULL;
	}

	struct ocre_container *container = NULL;
	const char *id = ocre_ipc_get(&answer, "id");

	if (!id) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Invalid answer: missing container ID");
		goto finish;
	}

	pthread_mutex_lock(&context->mutex);

	container = get_handle_locked(context, id, error);
	if (container) {
		container->detached = detached;

		const int stdio[OCRE_IPC_STDIO_COUNT] = {arguments->stdin_fd, arguments->stdout_fd,
							 arguments->stderr_fd};

		/* These are only sent when the container starts */

		for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
			container->stdio[i] = stdio[i] <= 0 ? i : stdio[i];
			container->explicit_stdio[i] = stdio[i] > 0;
		}
	}

	pthread_mutex_unlock(&context->mutex);

	const char *field = NULL;

	while (container && arguments->warning && (field = ocre_ipc_next(&answer, field))) {
		show_warning(ocre_ipc_value(field, "warning"), arguments->warning, arguments->warning_arg);
	}

finish:
	ocre_ipc_clear(&answer);

	return container;
}

struct ocre_container *ocre_context_get_container_by_id(struct ocre_context *context, const char *id,
							struct ocre_error *error)
{
	struct ocre_ipc_message answer;
	struct ocre_container_info info;

	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!context || !id) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no context or no container ID");
		return NULL;
	}

	if (get_container(context, id, &answer, &info, error)) {
		return NULL;
	}

	ocre_ipc_clear(&answer);

	pthread_mutex_lock(&context->mutex);

	struct ocre_container *container = get_handle_locked(context, id, error);
	if (container) {
		container->detached = info.detached;
	}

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

int ocre_context_remove_container(struct ocre_context *context, struct ocre_container *container,
				  struct ocre_error *error)
{
	int rc = -1;

	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!context || !container) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no context or no container");
		return -1;
	}

	/* Keep it locked during the call. Otherwise, another thread could create a container with the same ID and get
	 * this handle, just before we free it.
	 */

	pthread_mutex_lock(&context->mutex);

	/* It would be freed while it is still in the list of the other context */

	if (!has_handle_locked(context, container)) {
		ocre_error_set(error, OCRE_ERROR_NOT_FOUND, "The container does not exist");
	} else if (!call_simple(context, OCRE_IPC_REMOVE, "id", container->id, error)) {
		rc = 0;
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

/* The same as in the library */
static int check_arguments(bool valid, const char *missing, struct ocre_error *error)
{
	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!valid) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no context or no %s", missing);
	}

	return valid ? 0 : -1;
}

static int remove_by_name(const struct ocre_context *context, enum ocre_ipc_request request, const char *name,
			  struct ocre_error *error)
{
	if (check_arguments(context && name, "name", error)) {
		return -1;
	}

	const enum ocre_ipc_error rc = call_simple(context, request, "name", name, error);

	return rc == OCRE_IPC_ERROR_IN_USE ? 1 : rc ? -1 : 0;
}

int ocre_context_remove_volume(struct ocre_context *context, const char *name, struct ocre_error *error)
{
	return remove_by_name(context, OCRE_IPC_REMOVE_VOLUME, name, error);
}

int ocre_context_remove_image(struct ocre_context *context, const char *name, struct ocre_error *error)
{
	return remove_by_name(context, OCRE_IPC_REMOVE_IMAGE, name, error);
}

/* Send a request together with the files, as exchange(). This clears the request. It is not possible to send a closed
 * file descriptor, so it is replaced by one that does nothing. This is common if we are run by another daemon.
 */
static enum ocre_ipc_error call_with_files(const struct ocre_context *context, struct ocre_ipc_message *request,
					   const int fds[OCRE_IPC_STDIO_COUNT], struct ocre_ipc_wait *wait,
					   struct ocre_ipc_message *answer, struct ocre_error *error)
{
	int files[OCRE_IPC_STDIO_COUNT];

	const int null_fd = ocre_platform_open_null();
	if (null_fd < 0) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to open the files: %s", strerror(errno));
		*answer = (struct ocre_ipc_message){0};
		ocre_ipc_clear(request);
		return OCRE_IPC_ERROR_FAILED;
	}

	/* A file of Zephyr is open, but it does not have the flags */

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		const bool closed = fcntl(fds[i], F_GETFL) < 0 && errno == EBADF;

		files[i] = closed ? null_fd : fds[i];
	}

	const enum ocre_ipc_error rc = exchange(context, request, files, wait, answer, error);

	close(null_fd);

	return rc;
}

/* Store images, and tell which ones. This clears the request. */
static int store_images(const struct ocre_context *context, struct ocre_ipc_message *request,
			const int fds[OCRE_IPC_STDIO_COUNT], const struct ocre_image_options *options,
			struct ocre_error *error)
{
	const char *field = NULL;
	const char *name = NULL;
	struct ocre_ipc_message answer;

	ocre_ipc_add(request, "platform", options ? options->platform : NULL);

	const enum ocre_ipc_error rc = call_with_files(context, request, fds, NULL, &answer, error);

	/* Also after a failure, because the ones before it are stored */

	while (options && (field = ocre_ipc_next(&answer, field))) {
		const char *digest = ocre_ipc_value(field, "digest");
		const char *next = ocre_ipc_value(field, "name");

		name = next ? next : name;

		if (options->warning) {
			show_warning(ocre_ipc_value(field, "warning"), options->warning, options->arg);
		}

		/* The digest is the last field of an image */

		if (digest && options->loaded && is_printable(digest) && (!name || is_printable(name))) {
			options->loaded(options->arg, name, digest);
		}

		name = digest ? NULL : name;
	}

	ocre_ipc_clear(&answer);

	return rc ? -1 : 0;
}

/* Load images. Either the file or the URL is used. */
static int load_images(const struct ocre_context *context, const char *url, const int fds[OCRE_IPC_STDIO_COUNT],
		       const char *name, const struct ocre_image_options *options, struct ocre_error *error)
{
	struct ocre_ipc_message request = {.request = OCRE_IPC_LOAD};

	ocre_ipc_add(&request, "name", name);
	ocre_ipc_add(&request, "url", url);

	return store_images(context, &request, fds, options, error);
}

int ocre_context_pull_image(struct ocre_context *context, const char *name, int messages_fd,
			    const struct ocre_image_options *options, struct ocre_error *error)
{
	struct ocre_ipc_message request = {.request = OCRE_IPC_PULL};
	const int fds[OCRE_IPC_STDIO_COUNT] = {-1, -1, messages_fd};

	if (check_arguments(context && name, "name", error)) {
		return -1;
	}

	ocre_ipc_add(&request, "name", name);
	ocre_ipc_add(&request, "plain_http", options && options->plain_http ? "1" : NULL);
	ocre_ipc_add(&request, "if_registry", options && options->if_registry ? "1" : NULL);

	return store_images(context, &request, fds, options, error);
}

int ocre_context_login(struct ocre_context *context, const char *registry, const char *user, const char *password,
		       struct ocre_error *error)
{
	struct ocre_ipc_message answer;
	struct ocre_ipc_message request = {.request = user ? OCRE_IPC_LOGIN : OCRE_IPC_LOGOUT};

	if (check_arguments(context && registry && (!user || password), "registry or password", error)) {
		return -1;
	}

	if (user && !ocre_connection_is_private(context->connection)) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "Everybody in the network could read the password. Use a key for the connection");
		return -1;
	}

	ocre_ipc_add(&request, "registry", registry);
	ocre_ipc_add(&request, "user", user);
	ocre_ipc_add(&request, "password", user ? password : NULL);

	const enum ocre_ipc_error rc = call(context, &request, NULL, NULL, &answer, error);

	ocre_ipc_clear(&answer);

	return rc ? -1 : 0;
}

int ocre_context_load_image(struct ocre_context *context, int fd, const char *name,
			    const struct ocre_image_options *options, struct ocre_error *error)
{
	const int fds[OCRE_IPC_STDIO_COUNT] = {fd, -1, -1};

	if (check_arguments(context && fd >= 0, "file", error)) {
		return -1;
	}

	return load_images(context, NULL, fds, name, options, error);
}

int ocre_context_download_image(struct ocre_context *context, const char *url, const char *name, int messages_fd,
				const struct ocre_image_options *options, struct ocre_error *error)
{
	const int fds[OCRE_IPC_STDIO_COUNT] = {-1, -1, messages_fd};

	if (check_arguments(context && url, "URL", error)) {
		return -1;
	}

	return load_images(context, url, fds, name, options, error);
}

int ocre_context_save_image(struct ocre_context *context, const char *const *names, int fd, struct ocre_error *error)
{
	struct ocre_ipc_message answer;
	struct ocre_ipc_message request = {.request = OCRE_IPC_SAVE};
	const int fds[OCRE_IPC_STDIO_COUNT] = {-1, fd, -1};

	if (check_arguments(context && names && *names && fd >= 0, "name or file", error)) {
		return -1;
	}

	for (; *names; names++) {
		ocre_ipc_add(&request, "name", *names);
	}

	const enum ocre_ipc_error rc = call_with_files(context, &request, fds, NULL, &answer, error);

	ocre_ipc_clear(&answer);

	return rc ? -1 : 0;
}

int ocre_context_tag_image(struct ocre_context *context, const char *name, const char *new_name,
			   struct ocre_error *error)
{
	struct ocre_ipc_message answer;
	struct ocre_ipc_message request = {.request = OCRE_IPC_TAG_IMAGE};

	if (check_arguments(context && name && new_name, "name", error)) {
		return -1;
	}

	ocre_ipc_add(&request, "name", name);
	ocre_ipc_add(&request, "new_name", new_name);

	const enum ocre_ipc_error rc = call(context, &request, NULL, NULL, &answer, error);

	ocre_ipc_clear(&answer);

	return rc ? -1 : 0;
}

int ocre_context_inspect_image(struct ocre_context *context, const char *name,
			       void (*callback)(void *arg, const char *field, const char *value), void *arg,
			       struct ocre_error *error)
{
	const char *field = NULL;
	struct ocre_ipc_message answer;
	struct ocre_ipc_message request = {.request = OCRE_IPC_INSPECT_IMAGE};

	if (check_arguments(context && name && callback, "name or function", error)) {
		return -1;
	}

	ocre_ipc_add(&request, "name", name);

	if (call(context, &request, NULL, NULL, &answer, error)) {
		return -1;
	}

	while ((field = ocre_ipc_next(&answer, field))) {
		/* All the names that we know are shorter, but a newer daemon can have other ones */

		char type[32] = {0};
		const char *value = strchr(field, '=') + 1;

		strncpy(type, field, sizeof(type) - 1);
		type[strcspn(type, "=")] = '\0';
		callback(arg, type, value);
	}

	ocre_ipc_clear(&answer);

	return 0;
}

/* Everything here is shown to the user, so do not trust it. An image can have no name, and an old file no digest. */
static bool parse_image(const char *const values[5], struct ocre_image *image)
{
	char *end;
	const char *size = values[2];

	*image = (struct ocre_image){
		.name = *values[0] ? values[0] : NULL,
		.digest = values[1],
		.platform = values[3],
		.created = values[4],
	};

	if (!size || size[0] < '0' || size[0] > '9' || (!image->name && !image->digest)) {
		return false;
	}

	image->size = strtoull(size, &end, 10);

	return !*end && (!image->name || is_printable(image->name)) &&
	       (!image->digest || is_printable(image->digest)) && (!image->platform || is_printable(image->platform)) &&
	       (!image->created || is_printable(image->created));
}

/* Give each image of an answer to the function */
static int read_images(const struct ocre_ipc_message *answer,
		       void (*callback)(void *arg, const struct ocre_image *image), void *arg, struct ocre_error *error)
{
	static const char *const names[] = {"name", "digest", "size", "platform", "created"};
	const char *values[5];
	const char *last = NULL;
	struct ocre_image image;

	while ((last = read_entry(answer, last, names, values, 5)) && values[0]) {
		if (!parse_image(values, &image)) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Invalid answer: invalid image");
			return -1;
		}

		callback(arg, &image);
	}

	return 0;
}

int ocre_context_get_images(struct ocre_context *context, const char *name,
			    void (*callback)(void *arg, const struct ocre_image *image), void *arg,
			    struct ocre_error *error)
{
	struct ocre_ipc_message answer;
	struct ocre_ipc_message request = {.request = OCRE_IPC_IMAGES};

	if (check_arguments(context && callback, "function", error)) {
		return -1;
	}

	ocre_ipc_add(&request, "name", name);

	const enum ocre_ipc_error rc = exchange(context, &request, NULL, NULL, &answer, error);

	/* Also after a failure, because it is only about the image that is damaged */

	const int ret = read_images(&answer, callback, arg, error);

	ocre_ipc_clear(&answer);

	return rc ? -1 : ret;
}

int ocre_context_prune_images(struct ocre_context *context, bool all, bool dry_run,
			      void (*callback)(void *arg, const struct ocre_image *image), void *arg,
			      struct ocre_error *error)
{
	struct ocre_ipc_message answer;
	struct ocre_ipc_message request = {.request = OCRE_IPC_PRUNE_IMAGES};

	if (check_arguments(context && callback, "function", error)) {
		return -1;
	}

	ocre_ipc_add(&request, "all", all ? "1" : NULL);
	ocre_ipc_add(&request, "dry_run", dry_run ? "1" : NULL);

	const enum ocre_ipc_error rc = exchange(context, &request, NULL, NULL, &answer, error);

	/* Also after a failure, because the ones before it are removed */

	const int ret = read_images(&answer, callback, arg, error);

	ocre_ipc_clear(&answer);

	return rc == OCRE_IPC_ERROR_IN_USE ? 1 : rc ? -1 : ret;
}

int ocre_context_get_volumes(struct ocre_context *context, void (*callback)(void *arg, const char *name), void *arg,
			     struct ocre_error *error)
{
	static const char *const names[] = {"name"};
	const char *name;
	const char *last = NULL;
	int ret = 0;
	struct ocre_ipc_message answer;
	struct ocre_ipc_message request = {.request = OCRE_IPC_VOLUMES};

	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!context || !callback) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no context or no function");
		return -1;
	}

	if (call(context, &request, NULL, NULL, &answer, error)) {
		return -1;
	}

	while (!ret && (last = read_entry(&answer, last, names, &name, 1)) && name) {
		if (ocre_is_valid_name(name)) {
			callback(arg, name);
		} else {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Invalid answer: invalid volume");
			ret = -1;
		}
	}

	ocre_ipc_clear(&answer);

	return ret;
}

static void count_container(void *arg, const struct ocre_container_info *info)
{
	int *count = arg;

	(void)info;

	(*count)++;
}

int ocre_context_get_container_count(struct ocre_context *context)
{
	int count = 0;

	return ocre_context_get_containers(context, NULL, count_container, &count, NULL) ? -1 : count;
}

int ocre_context_get_containers(struct ocre_context *context, const char *id,
				void (*callback)(void *arg, const struct ocre_container_info *info), void *arg,
				struct ocre_error *error)
{
	const char *last = NULL;
	struct ocre_container_info info;
	struct ocre_ipc_message answer;
	struct ocre_ipc_message request = {.request = OCRE_IPC_CONTAINERS};

	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!context || !callback) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no context or no function");
		return -1;
	}

	ocre_ipc_add(&request, "id", id);

	if (call(context, &request, NULL, NULL, &answer, error)) {
		return -1;
	}

	while ((last = read_container(&answer, last, &info, error))) {
		callback(arg, &info);
	}

	ocre_ipc_clear(&answer);

	return info.id ? -1 : 0;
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
		struct ocre_ipc_message answer;
		struct ocre_ipc_message request = {.request = OCRE_IPC_INFO};

		const char *workdir =
			call(context, &request, NULL, NULL, &answer, NULL) ? NULL : ocre_ipc_get(&answer, "workdir");

		mutable_context->working_directory = workdir ? strdup(workdir) : NULL;
		ocre_ipc_clear(&answer);
	}

	pthread_mutex_unlock(&mutable_context->mutex);

	return context->working_directory;
}

/* Container functions, from container.h */

/* The exit status, as waitpid() gives it */
static int read_exit_status(const struct ocre_ipc_message *answer)
{
	const char *exit_code = ocre_ipc_get(answer, "exit_code");
	const char *signal = ocre_ipc_get(answer, "signal");

	return OCRE_W_EXITCODE(exit_code ? atoi(exit_code) : 0, signal ? atoi(signal) : 0);
}

int ocre_container_start(struct ocre_container *container, struct ocre_error *error)
{
	return ocre_container_start_and_wait(container, NULL, -1, error);
}

/* After a signal, the daemon kills the container, because its client is gone. But this takes a moment, and until then
 * the container still reads the terminal. If this program ended now, it would take what the user types for the shell.
 * With another signal, the user does not have to wait.
 */
static void wait_for_the_end(struct ocre_container *container, const struct ocre_platform_signals *signals)
{
	struct ocre_ipc_message answer;
	struct ocre_ipc_message request = {.request = OCRE_IPC_WAIT};
	struct ocre_ipc_wait wait = {.mask = &signals->wait_mask, .cancel_fd = -1};

	ocre_ipc_add(&request, "id", container->id);
	call(container->context, &request, NULL, &wait, &answer, NULL);
	ocre_ipc_clear(&answer);
}

int ocre_container_start_and_wait(struct ocre_container *container, int *status, int cancel_fd,
				  struct ocre_error *error)
{
	static const char *const names[OCRE_IPC_STDIO_COUNT] = {"direct_stdin", "direct_stdout", "direct_stderr"};
	struct ocre_ipc_message answer;
	struct ocre_ipc_message request = {.request = OCRE_IPC_START};
	struct ocre_ipc_wait wait = {.cancel_fd = cancel_fd};

	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!container) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no container");
		return -1;
	}

	ocre_ipc_add(&request, "id", container->id);

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		ocre_ipc_add(&request, names[i], container->explicit_stdio[i] ? "1" : NULL);
	}

	/* Otherwise, the daemon kills the container if the wait is cancelled */

	ocre_ipc_add(&request, "keep", cancel_fd >= 0 ? "1" : NULL);

	/* A detached container does not use our input. Over the network, somebody else could miss what we read of it.
	 */

	const bool has_input = !container->detached || container->explicit_stdio[0];
	const int fds[OCRE_IPC_STDIO_COUNT] = {has_input ? container->stdio[0] : -1, container->stdio[1],
					       container->stdio[2]};

	struct ocre_platform_signals signals;
	const bool shares_terminal =
		!container->detached && cancel_fd < 0 && ocre_connection_is_local(container->context->connection);
	const bool held = shares_terminal && ocre_platform_signals_hold(&signals);

	wait.mask = held ? &signals.wait_mask : NULL;

	const enum ocre_ipc_error rc = call_with_files(container->context, &request, fds, &wait, &answer, error);

	if (held && signals.arrived) {
		wait_for_the_end(container, &signals);
	}

	if (held) {
		ocre_platform_signals_release(&signals);
	}

	/* A container that is not detached has ended, and this is its exit status */

	if (!rc && status) {
		*status = read_exit_status(&answer);
	}

	ocre_ipc_clear(&answer);

	/* These were only for this time */

	ocre_container_set_foreground(container, -1, -1);

	if (!container->explicit_stdio[0]) {
		container->stdio[0] = STDIN_FILENO;
	}

	return wait.cancelled ? 1 : rc ? -1 : 0;
}

ocre_container_status_t ocre_container_get_status(struct ocre_container *container)
{
	struct ocre_ipc_message answer;
	struct ocre_container_info info;

	if (!container || get_container(container->context, container->id, &answer, &info, NULL)) {
		return OCRE_CONTAINER_STATUS_UNKNOWN;
	}

	ocre_ipc_clear(&answer);

	return info.status;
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
	struct ocre_ipc_message answer;
	struct ocre_container_info info;

	if (!get_container(container->context, container->id, &answer, &info, NULL)) {
		LL_FOREACH(container->images, image)
		{
			if (!strcmp(image->name, info.image)) {
				break;
			}
		}

		char *name = image ? NULL : strdup(info.image);

		if (name && (image = malloc(sizeof(*image)))) {
			image->name = name;
			LL_PREPEND(mutable_container->images, image);
		} else {
			free(name);
		}

		ocre_ipc_clear(&answer);
	}

	pthread_mutex_unlock(&container->context->mutex);

	return image ? image->name : NULL;
}

bool ocre_container_is_detached(struct ocre_container *container)
{
	struct ocre_ipc_message answer;
	struct ocre_container_info info;

	if (!container || get_container(container->context, container->id, &answer, &info, NULL)) {
		return false;
	}

	ocre_ipc_clear(&answer);

	return info.detached;
}

static int control(const struct ocre_container *container, enum ocre_ipc_request request, struct ocre_error *error)
{
	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!container) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no container");
		return -1;
	}

	return call_simple(container->context, request, "id", container->id, error) ? -1 : 0;
}

int ocre_container_pause(struct ocre_container *container, struct ocre_error *error)
{
	return control(container, OCRE_IPC_PAUSE, error);
}

int ocre_container_unpause(struct ocre_container *container, struct ocre_error *error)
{
	return control(container, OCRE_IPC_UNPAUSE, error);
}

int ocre_container_stop(struct ocre_container *container, struct ocre_error *error)
{
	return control(container, OCRE_IPC_STOP, error);
}

int ocre_container_kill(struct ocre_container *container, struct ocre_error *error)
{
	return control(container, OCRE_IPC_KILL, error);
}

static int end_and_wait(const struct ocre_container *container, enum ocre_ipc_request type, int timeout_ms,
			int cancel_fd, struct ocre_error *error)
{
	char text[16];
	struct ocre_ipc_message answer;
	struct ocre_ipc_message request = {.request = type};
	struct ocre_ipc_wait wait = {.cancel_fd = cancel_fd};

	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!container) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no container");
		return -1;
	}

	snprintf(text, sizeof(text), "%d", timeout_ms > 0 ? timeout_ms : 0);
	ocre_ipc_add(&request, "id", container->id);
	ocre_ipc_add(&request, "wait", text);

	const enum ocre_ipc_error rc = call(container->context, &request, NULL, &wait, &answer, error);

	ocre_ipc_clear(&answer);

	return wait.cancelled ? 1 : rc ? -1 : 0;
}

int ocre_container_stop_and_wait(struct ocre_container *container, int timeout_ms, int cancel_fd,
				 struct ocre_error *error)
{
	return end_and_wait(container, OCRE_IPC_STOP, timeout_ms, cancel_fd, error);
}

int ocre_container_kill_and_wait(struct ocre_container *container, int cancel_fd, struct ocre_error *error)
{
	return end_and_wait(container, OCRE_IPC_KILL, OCRE_KILL_TIMEOUT_MS, cancel_fd, error);
}

int ocre_container_logs(struct ocre_container *container, bool follow, int cancel_fd, int stdout_fd, int stderr_fd,
			struct ocre_error *error)
{
	struct ocre_ipc_message answer;
	struct ocre_ipc_message request = {.request = OCRE_IPC_LOGS};
	struct ocre_ipc_wait wait = {.cancel_fd = follow ? cancel_fd : -1};

	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!container) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no container");
		return -1;
	}

	/* Only who runs the containers is sure to have the permission to read the log. The first one is not used. */

	const int fds[OCRE_IPC_STDIO_COUNT] = {stdout_fd, stdout_fd, stderr_fd};

	ocre_ipc_add(&request, "id", container->id);
	ocre_ipc_add(&request, "follow", follow ? "1" : NULL);

	const enum ocre_ipc_error rc = call_with_files(container->context, &request, fds, &wait, &answer, error);

	ocre_ipc_clear(&answer);

	return wait.cancelled ? 1 : rc ? -1 : 0;
}

int ocre_container_attach(struct ocre_container *container, int stdin_fd, int stdout_fd, int stderr_fd,
			  const char *detach_keys, struct ocre_error *error)
{
	struct ocre_platform_terminal terminal;
	struct ocre_ipc_message answer;
	struct ocre_ipc_message request = {.request = OCRE_IPC_ATTACH};

	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!container) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no container");
		return -1;
	}

	/* Who runs the containers copies the data, and looks for the keys */

	ocre_platform_terminal_open(&terminal, stdin_fd);

	const int fds[OCRE_IPC_STDIO_COUNT] = {terminal.input, stdout_fd, stderr_fd};
	struct ocre_ipc_wait wait = {.mask = &terminal.wait_mask, .cancel_fd = -1};

	ocre_ipc_add(&request, "id", container->id);
	ocre_ipc_add(&request, "terminal", terminal.raw ? "1" : NULL);
	ocre_ipc_add(&request, "keys", detach_keys);

	const enum ocre_ipc_error rc = call_with_files(container->context, &request, fds, &wait, &answer, error);

	const bool left = ocre_ipc_get(&answer, "left");

	ocre_ipc_clear(&answer);
	ocre_platform_terminal_close(&terminal);

	return rc ? -1 : left ? 1 : 0;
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

int ocre_container_set_input(struct ocre_container *container, int stdin_fd)
{
	if (!container || container->detached || container->explicit_stdio[0]) {
		return -1;
	}

	container->stdio[0] = stdin_fd;

	return 0;
}

int ocre_container_wait(struct ocre_container *container, int *status, int cancel_fd, struct ocre_error *error)
{
	struct ocre_ipc_message answer;
	struct ocre_ipc_message request = {.request = OCRE_IPC_WAIT};
	struct ocre_ipc_wait wait = {.cancel_fd = cancel_fd};

	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!container) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no container");
		return -1;
	}

	ocre_ipc_add(&request, "id", container->id);

	const enum ocre_ipc_error rc = call(container->context, &request, NULL, &wait, &answer, error);

	if (!rc && status) {
		*status = read_exit_status(&answer);
	}

	ocre_ipc_clear(&answer);

	return wait.cancelled ? 1 : rc ? -1 : 0;
}
