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
#include <stdint.h>

/*
 * Ocre IPC protocol
 *
 * The client opens one connection per request, sends a single request, and receives a single response.
 *
 * Requests and responses are CBOR lists. In the stream, each of them is wrapped in a CBOR byte string (CBOR-in-CBOR),
 * so the receiver knows how many bytes to wait for before decoding the message:
 *
 *   request  = bstr .cbor [version: uint, command: uint, id: tstr / nil, * parameters]
 *   response = bstr .cbor [version: uint, command: uint, error: uint, result: int, string: tstr / nil,
 *                          strings: [* tstr] / nil]
 *
 * This file does not do any I/O. Check transport.h for that.
 */

/** Increment this whenever the encoding of the messages changes */
#define OCRE_IPC_VERSION	  1

/** Maximum size of an encoded message, excluding the frame header */
#define OCRE_IPC_MESSAGE_MAX	  65535

/** Size of the header of the largest frame: initial byte and 16-bit length */
#define OCRE_IPC_FRAME_HEADER_MAX 3

/** Maximum size of a frame */
#define OCRE_IPC_FRAME_MAX	  (OCRE_IPC_FRAME_HEADER_MAX + OCRE_IPC_MESSAGE_MAX)

/** stdin, stdout and stderr */
#define OCRE_IPC_STDIO_COUNT	  3

/** How many strings there are for each image in the response to OCRE_IPC_GET_IMAGES */
#define OCRE_IPC_IMAGE_STRINGS	  3

enum ocre_ipc_command {
	/* Context */
	OCRE_IPC_CREATE_CONTAINER = 1,
	OCRE_IPC_GET_CONTAINER = 2,
	OCRE_IPC_REMOVE_CONTAINER = 3,
	OCRE_IPC_GET_CONTAINER_COUNT = 4,
	OCRE_IPC_GET_CONTAINERS = 5,
	OCRE_IPC_GET_WORKING_DIRECTORY = 6,

	/* Container */
	OCRE_IPC_CONTAINER_START = 7,
	OCRE_IPC_CONTAINER_GET_STATUS = 8,
	OCRE_IPC_CONTAINER_GET_IMAGE = 9,
	OCRE_IPC_CONTAINER_IS_DETACHED = 10,
	OCRE_IPC_CONTAINER_PAUSE = 11,
	OCRE_IPC_CONTAINER_UNPAUSE = 12,
	OCRE_IPC_CONTAINER_STOP = 13,
	OCRE_IPC_CONTAINER_KILL = 14,
	OCRE_IPC_CONTAINER_WAIT = 15,
	OCRE_IPC_CONTAINER_ATTACH = 16,

	/* The ID is the name of the volume */
	OCRE_IPC_REMOVE_VOLUME = 17,

	/* The ID is the name of the image */
	OCRE_IPC_REMOVE_IMAGE = 18,

	/* The ID is the name of the image, or NULL for all of them. The response has OCRE_IPC_IMAGE_STRINGS for each
	 * image: the name, the size and the SHA-256 digest.
	 */
	OCRE_IPC_GET_IMAGES = 19,

	OCRE_IPC_GET_VOLUMES = 20,

	/* The ID is the name of the new image */
	OCRE_IPC_PULL_IMAGE = 21,

	OCRE_IPC_CONTAINER_LOGS = 22,
};

/** Reasons for which a request could not be served. These are sent to the client in the response. */
enum ocre_ipc_error {
	OCRE_IPC_OK = 0,
	OCRE_IPC_ERROR_MALFORMED = 1, /**< The message could not be decoded */
	OCRE_IPC_ERROR_VERSION = 2,   /**< The message uses another version of the protocol */
	OCRE_IPC_ERROR_COMMAND = 3,   /**< The command does not exist */
	OCRE_IPC_ERROR_NOT_FOUND = 4, /**< There is no such container */
	OCRE_IPC_ERROR_FAILED = 5,    /**< The operation failed. Check the daemon log for details. */
	OCRE_IPC_ERROR_TOO_LARGE = 6, /**< The message does not fit in a frame */
	OCRE_IPC_ERROR_NO_MEMORY = 7, /**< Out of memory */
};

struct ocre_ipc_request {
	uint32_t command;

	/** ID of the container, or name of the volume or image. NULL if not applicable, if a new container should have
	 * a random ID, or for all the images. */
	char *id;

	/* OCRE_IPC_CREATE_CONTAINER. The arrays are NULL-terminated and can be NULL. */
	char *image;
	char *runtime;
	bool detached;
	bool auto_remove;
	bool interactive;
	char *restart;
	char **argv;
	char **envp;
	char **capabilities;
	char **mounts;
	char **devices;

	/* OCRE_IPC_GET_CONTAINERS */
	int32_t max_size;

	/* OCRE_IPC_PULL_IMAGE */
	char *url;

	/** OCRE_IPC_CONTAINER_START. True for each file descriptor explicitly set by the user of the client library,
	 * and false if it is just the standard one of the client process.
	 */
	bool explicit_stdio[OCRE_IPC_STDIO_COUNT];

	/* OCRE_IPC_CONTAINER_LOGS */
	bool follow;
};

struct ocre_ipc_response {
	uint32_t command;
	uint32_t error; /**< enum ocre_ipc_error. The other fields are only valid if this is OCRE_IPC_OK. */
	int32_t result;
	char *string;
	char **strings; /**< NULL-terminated array */
};

/**
 * @brief Get the name of a command
 */
const char *ocre_ipc_strcommand(uint32_t command);

/**
 * @brief Get a description of an error
 */
const char *ocre_ipc_strerror(uint32_t error);

/**
 * @brief Find the message in a frame
 *
 * @param data The received bytes, starting from the beginning of the frame
 * @param len The number of received bytes
 * @param[out] offset Position of the message in data
 * @param[out] message_len Length of the message
 *
 * @return 1 if the frame is complete, 0 if more bytes are needed, negative if this is not a valid frame
 */
int ocre_ipc_frame_decode(const uint8_t *data, size_t len, size_t *offset, size_t *message_len);

/**
 * @brief Encode a request, including the frame
 *
 * @param request The request to encode. It is not modified.
 * @param[out] frame The encoded frame. Should be freed by the caller.
 * @param[out] len Length of the encoded frame
 *
 * @return OCRE_IPC_OK on success
 */
enum ocre_ipc_error ocre_ipc_request_encode(const struct ocre_ipc_request *request, uint8_t **frame, size_t *len);

/**
 * @brief Decode a request
 *
 * @param message The message, without the frame
 * @param len Length of the message
 * @param[out] request The decoded request. Should be cleared with ocre_ipc_request_clear(), even on failure.
 *
 * @return OCRE_IPC_OK on success
 */
enum ocre_ipc_error ocre_ipc_request_decode(const uint8_t *message, size_t len, struct ocre_ipc_request *request);

/**
 * @brief Free all the memory allocated by ocre_ipc_request_decode()
 */
void ocre_ipc_request_clear(struct ocre_ipc_request *request);

/**
 * @brief Encode a response, including the frame. Check ocre_ipc_request_encode()
 */
enum ocre_ipc_error ocre_ipc_response_encode(const struct ocre_ipc_response *response, uint8_t **frame, size_t *len);

/**
 * @brief Decode a response. Check ocre_ipc_request_decode()
 */
enum ocre_ipc_error ocre_ipc_response_decode(const uint8_t *message, size_t len, struct ocre_ipc_response *response);

/**
 * @brief Free all the memory allocated by ocre_ipc_response_decode()
 */
void ocre_ipc_response_clear(struct ocre_ipc_response *response);

/**
 * @brief Free a NULL-terminated array of strings
 */
void ocre_ipc_strings_free(char **strings);

#endif /* OCRE_IPC_PROTOCOL_H */
