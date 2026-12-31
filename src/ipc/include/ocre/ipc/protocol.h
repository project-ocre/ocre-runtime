/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_IPC_PROTOCOL_H
#define OCRE_IPC_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/**
 * @file
 * @brief Messages between the client, the daemon, and the supervisors of the containers
 *
 * A message is text: a first line, one "name=value" on each line, and an empty line.
 * docs/how-it-works/ControlProtocol.md describes it, and all the requests with their fields.
 *
 * This file does not do any I/O. Check transport.h for that.
 */

/** Increment this only if something that exists gets another meaning */
#define OCRE_IPC_VERSION 1

/** Maximum size of a request, as it is sent. There is none for an answer. NuttX has less memory, so its makefile sets
 * another one.
 */
#ifndef OCRE_IPC_REQUEST_MAX
#define OCRE_IPC_REQUEST_MAX 65535
#endif

/** stdin, stdout and stderr */
#define OCRE_IPC_STDIO_COUNT 3

/** How often a client sends a request at most, if the answer is always that the daemon closes the connection */
#define OCRE_IPC_MAX_TRIES   5

/** What a client can ask for. docs/how-it-works/ControlProtocol.md describes each request. */
enum ocre_ipc_request {
	OCRE_IPC_NONE, /**< Not a request, but for example an answer */
	OCRE_IPC_INFO,
	OCRE_IPC_CONTAINERS,
	OCRE_IPC_CREATE,
	OCRE_IPC_START,
	OCRE_IPC_WAIT,
	OCRE_IPC_STOP,
	OCRE_IPC_KILL,
	OCRE_IPC_PAUSE,
	OCRE_IPC_UNPAUSE,
	OCRE_IPC_REMOVE,
	OCRE_IPC_ATTACH,
	OCRE_IPC_LOGS,
	OCRE_IPC_IMAGES,
	OCRE_IPC_INSPECT_IMAGE,
	OCRE_IPC_PULL,
	OCRE_IPC_LOAD,
	OCRE_IPC_SAVE,
	OCRE_IPC_TAG_IMAGE,
	OCRE_IPC_REMOVE_IMAGE,
	OCRE_IPC_PRUNE_IMAGES,
	OCRE_IPC_VOLUMES,
	OCRE_IPC_REMOVE_VOLUME,
	OCRE_IPC_LOGIN,
	OCRE_IPC_LOGOUT,
	OCRE_IPC_REQUEST_COUNT, /**< How many values there are before this one */
};

/** Reasons for which a request could not be served */
enum ocre_ipc_error {
	OCRE_IPC_OK,
	OCRE_IPC_ERROR_MALFORMED,
	OCRE_IPC_ERROR_VERSION,
	OCRE_IPC_ERROR_UNKNOWN_REQUEST,
	OCRE_IPC_ERROR_UNKNOWN_FIELD,
	OCRE_IPC_ERROR_TOO_LARGE,
	OCRE_IPC_ERROR_BUSY,
	OCRE_IPC_ERROR_CLOSING, /**< The connection is closed, and nobody has read the request */
	OCRE_IPC_ERROR_NOT_FOUND,
	OCRE_IPC_ERROR_EXISTS,
	OCRE_IPC_ERROR_IN_USE,
	OCRE_IPC_ERROR_NOT_RUNNING,
	OCRE_IPC_ERROR_FAILED, /**< Everything else, also if there is no memory */
};

/** A request or an answer. Empty if everything is zero. To be cleared with ocre_ipc_clear(). */
struct ocre_ipc_message {
	enum ocre_ipc_request request; /**< Only in a request */
	enum ocre_ipc_error error;     /**< Only in an answer */

	/** Each one is "name=value" and ends with a zero byte. This is also the format of the settings of a container,
	 * check ocre_container_config_encode().
	 */
	char *fields;
	size_t size; /**< Of all the fields together, in bytes */

	bool failed; /**< There was no memory for a field */
};

/**
 * @brief Tell if the connection cannot be used for another request after this answer. Then the daemon closes it.
 */
static inline bool ocre_ipc_is_last(enum ocre_ipc_error error)
{
	return error != OCRE_IPC_OK && error <= OCRE_IPC_ERROR_CLOSING;
}

/** What there is to know about a request */
struct ocre_ipc_info {
	const char *name; /**< As it is in the first line of the message */

	/** The fields that it can have. "NAME*" can be there more than once. "NAME=VALUE" can only have this value. */
	const char *fields[15];

	int required; /**< The first fields, up to this number, must be there */
	bool files;   /**< It comes with the three standard streams of the client, as files or with "streams=inside" */
	bool waits;   /**< It can take for as long as a container runs, or as the user wants */
};

/**
 * @brief Get what there is to know about a request
 */
const struct ocre_ipc_info *ocre_ipc_get_info(enum ocre_ipc_request request);

/**
 * @brief Add a field to a message
 *
 * If there is no memory, the message is marked as failed. Then a request cannot be sent, and an answer only tells that
 * it has failed.
 *
 * @param value The value. With NULL, this does nothing.
 */
void ocre_ipc_add(struct ocre_ipc_message *message, const char *name, const char *value);

/**
 * @brief Get the next field of a message, as "name=value"
 *
 * @param field The current field, or NULL to get the first one
 *
 * @return The field, or NULL after the last one
 */
const char *ocre_ipc_next(const struct ocre_ipc_message *message, const char *field);

/**
 * @brief Get the value of a field, or NULL if it has another name
 */
static inline const char *ocre_ipc_value(const char *field, const char *name)
{
	const size_t len = strlen(name);

	return !strncmp(field, name, len) && field[len] == '=' ? field + len + 1 : NULL;
}

/**
 * @brief Get the value of the first field with this name, or NULL if there is none
 */
const char *ocre_ipc_get(const struct ocre_ipc_message *message, const char *name);

/**
 * @brief Encode a message
 *
 * @param message The message. It is not modified.
 * @param answer True if it is an answer, and false if it is a request
 * @param[out] data The encoded message. Should be freed by the caller. Only valid on success.
 * @param[out] len Length of the encoded message
 *
 * @return OCRE_IPC_OK on success
 */
enum ocre_ipc_error ocre_ipc_encode(const struct ocre_ipc_message *message, bool answer, char **data, size_t *len);

/**
 * @brief Find the end of an encoded message
 *
 * @param data The received bytes, starting from the beginning of the message
 * @param len The number of received bytes
 *
 * @return Length of the message, or 0 if it is not complete
 */
size_t ocre_ipc_find_end(const char *data, size_t len);

/**
 * @brief Decode a message, which has to be complete
 *
 * A request is only valid if it has the right fields. In an answer, the ones that we do not know are ignored.
 *
 * @param data The encoded message
 * @param len Length of the encoded message
 * @param answer True if it is an answer, and false if it is a request
 * @param[out] message The message. On failure, this is the answer that tells the reason, with the error and a field
 * "message". Should be cleared with ocre_ipc_clear(), also on failure.
 *
 * @return OCRE_IPC_OK on success, also if it is an answer with an error
 */
enum ocre_ipc_error ocre_ipc_decode(const char *data, size_t len, bool answer, struct ocre_ipc_message *message);

/**
 * @brief Free the fields of a message. After this, it is empty.
 */
void ocre_ipc_clear(struct ocre_ipc_message *message);

#endif /* OCRE_IPC_PROTOCOL_H */
