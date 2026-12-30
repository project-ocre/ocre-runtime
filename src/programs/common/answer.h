/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_ANSWER_H
#define OCRE_ANSWER_H

#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/ocre.h>
#include <ocre/ipc/protocol.h>

/**
 * @file
 * @brief What who runs the containers writes in more than one place. The client reads it.
 */

/**
 * @brief Get the name of a status in the protocol
 *
 * OCRE_CONTAINER_STATUS_UNKNOWN has the same name as OCRE_CONTAINER_STATUS_ERROR.
 */
static inline const char *ocre_answer_status_name(ocre_container_status_t status)
{
	static const char *const names[] = {
		[OCRE_CONTAINER_STATUS_UNKNOWN] = "error",   [OCRE_CONTAINER_STATUS_CREATED] = "created",
		[OCRE_CONTAINER_STATUS_RUNNING] = "running", [OCRE_CONTAINER_STATUS_PAUSED] = "paused",
		[OCRE_CONTAINER_STATUS_EXITED] = "exited",   [OCRE_CONTAINER_STATUS_STOPPED] = "stopped",
		[OCRE_CONTAINER_STATUS_ERROR] = "error",
	};

	return names[status];
}

/**
 * @brief Get the status of a container that does not run
 *
 * @param started If it was ever started
 * @param stopped If the last run has ended with stop or kill, and not by itself
 */
static inline ocre_container_status_t ocre_answer_get_status(bool started, bool stopped)
{
	if (!started) {
		return OCRE_CONTAINER_STATUS_CREATED;
	}

	return stopped ? OCRE_CONTAINER_STATUS_STOPPED : OCRE_CONTAINER_STATUS_EXITED;
}

/**
 * @brief Add the fields about a container
 *
 * @param answer The answer. A request for a list has these fields once for each container.
 */
static inline void ocre_answer_add_container(struct ocre_ipc_message *answer, const char *id, const char *image,
					     ocre_container_status_t status, bool detached)
{
	ocre_ipc_add(answer, "id", id);
	ocre_ipc_add(answer, "image", image);
	ocre_ipc_add(answer, "status", ocre_answer_status_name(status));
	ocre_ipc_add(answer, "detached", detached ? "1" : NULL);
}

/**
 * @brief Get the field "wait" of a request to stop or kill a container
 *
 * @param request The request
 * @param error Set if this is not a number of milliseconds
 *
 * @return The milliseconds. Negative without the field, or if it is not valid.
 */
static inline int ocre_answer_get_wait(const struct ocre_ipc_message *request, struct ocre_error *error)
{
	const char *text = ocre_ipc_get(request, "wait");
	int64_t value = 0;

	if (!text) {
		return -1;
	}

	for (const char *digit = text; *digit && value <= INT_MAX; digit++) {
		value = *digit >= '0' && *digit <= '9' ? 10 * value + *digit - '0' : INT64_MAX;
	}

	if (!*text || value > INT_MAX) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "'%s' is not a number of milliseconds", text);
		return -1;
	}

	return (int)value;
}

/**
 * @brief Add how a container has ended: the field "signal" if it was killed, and otherwise "exit_code"
 *
 * @param exit_status In the format of ocre_container_wait()
 */
static inline void ocre_answer_add_exit_status(struct ocre_ipc_message *answer, int exit_status)
{
	char number[16];
	const bool killed = OCRE_WIFSIGNALED(exit_status);

	snprintf(number, sizeof(number), "%d", killed ? OCRE_WTERMSIG(exit_status) : OCRE_WEXITSTATUS(exit_status));
	ocre_ipc_add(answer, killed ? "signal" : "exit_code", number);
}

/**
 * @brief Tell a client why its request has failed, with the error of a function of the library
 *
 * What is already in the answer stays, such as the images that were stored before the failure. Without an error, it
 * does nothing.
 */
static inline void ocre_answer_set_error(struct ocre_ipc_message *answer, const struct ocre_error *error)
{
	static const enum ocre_ipc_error reasons[] = {
		[OCRE_ERROR_NONE] = OCRE_IPC_OK,
		[OCRE_ERROR_NOT_FOUND] = OCRE_IPC_ERROR_NOT_FOUND,
		[OCRE_ERROR_EXISTS] = OCRE_IPC_ERROR_EXISTS,
		[OCRE_ERROR_IN_USE] = OCRE_IPC_ERROR_IN_USE,
		[OCRE_ERROR_NOT_RUNNING] = OCRE_IPC_ERROR_NOT_RUNNING,
		[OCRE_ERROR_FAILED] = OCRE_IPC_ERROR_FAILED,
	};

	if (error->code) {
		/* If something is missing in the answer, the reason is more important */

		if (answer->failed) {
			ocre_ipc_clear(answer);
		}

		answer->error = reasons[error->code];

		/* One for each line */

		char *text = strdup(error->text);

		for (char *line = text; line;) {
			char *end = strchr(line, '\n');

			if (end) {
				*end++ = '\0';
			}

			ocre_ipc_add(answer, "message", line);
			line = end;
		}

		if (!text) {
			ocre_ipc_add(answer, "message", "Not enough memory");
		}

		free(text);
	}
}

/**
 * @brief The opposite of ocre_answer_set_error(), for who gets the answer. Without a failure, it does nothing.
 *
 * @param error Check ocre_error_set()
 */
static inline void ocre_answer_get_error(const struct ocre_ipc_message *answer, struct ocre_error *error)
{
	enum ocre_error_code code = OCRE_ERROR_FAILED;
	const char *field = NULL;
	bool any = false;

	switch (answer->error) {
		case OCRE_IPC_OK:
			return;
		case OCRE_IPC_ERROR_NOT_FOUND:
			code = OCRE_ERROR_NOT_FOUND;
			break;
		case OCRE_IPC_ERROR_EXISTS:
			code = OCRE_ERROR_EXISTS;
			break;
		case OCRE_IPC_ERROR_IN_USE:
			code = OCRE_ERROR_IN_USE;
			break;
		case OCRE_IPC_ERROR_NOT_RUNNING:
			code = OCRE_ERROR_NOT_RUNNING;
			break;
		default:
			/* The others are not possible with the library, so the text has to be enough */

			break;
	}

	while ((field = ocre_ipc_next(answer, field))) {
		const char *message = ocre_ipc_value(field, "message");

		if (message && !any) {
			ocre_error_set(error, code, "%s", message);
			any = true;
		} else if (message) {
			ocre_error_add_line(error, "%s", message);
		}
	}

	if (!any) {
		ocre_error_set(error, code, "The reason is not known");
	}
}

/**
 * @brief Add the fields about an image. This can be the function for ocre_context_get_images() and
 * ocre_context_prune_images().
 *
 * @param answer A struct ocre_ipc_message
 */
static inline void ocre_answer_add_image(void *answer, const struct ocre_image *image)
{
	char size[32];

	snprintf(size, sizeof(size), "%ju", (uintmax_t)image->size);

	/* The name is always there, because it is the first field of each image */

	ocre_ipc_add(answer, "name", image->name ? image->name : "");
	ocre_ipc_add(answer, "digest", image->digest);
	ocre_ipc_add(answer, "platform", image->platform);
	ocre_ipc_add(answer, "size", size);
	ocre_ipc_add(answer, "created", image->created);
}

/** @brief Add a field about an image. This can be the function for ocre_context_inspect_image(). */
static inline void ocre_answer_add_image_field(void *answer, const char *field, const char *value)
{
	ocre_ipc_add(answer, field, value);
}

/** @brief Add an image that was stored. This can be the function in struct ocre_image_options. */
static inline void ocre_answer_add_loaded(void *answer, const char *name, const char *digest)
{
	/* The digest is always there, so it ends the fields of each image */

	ocre_ipc_add(answer, "name", name);
	ocre_ipc_add(answer, "digest", digest);
}

/** @brief Add a warning for the user. The same. */
static inline void ocre_answer_add_warning(void *answer, const char *text)
{
	ocre_ipc_add(answer, "warning", text);
}

/**
 * @brief Get the values of a field that can be there more than once
 *
 * @return The values, ending with NULL. They belong to the message, and only the array has to be freed. NULL if there
 * is no memory.
 */
static inline const char **ocre_answer_get_list(const struct ocre_ipc_message *message, const char *name)
{
	size_t count = 0;
	const char *field = NULL;

	while ((field = ocre_ipc_next(message, field))) {
		count += ocre_ipc_value(field, name) != NULL;
	}

	const char **values = calloc(count + 1, sizeof(*values));

	for (count = 0; values && (field = ocre_ipc_next(message, field));) {
		const char *value = ocre_ipc_value(field, name);

		if (value) {
			values[count++] = value;
		}
	}

	return values;
}

/**
 * @brief Add the field about a volume. This can be the function for ocre_context_get_volumes().
 *
 * @param answer A struct ocre_ipc_message
 */
static inline void ocre_answer_add_volume(void *answer, const char *name)
{
	ocre_ipc_add(answer, "name", name);
}

#endif /* OCRE_ANSWER_H */
