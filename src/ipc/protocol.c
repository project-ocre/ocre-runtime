/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdlib.h>
#include <string.h>

#include <zcbor_common.h>
#include <zcbor_decode.h>
#include <zcbor_encode.h>

#include <ocre/ipc/protocol.h>

/* Nested containers while decoding: message list, arguments list */
#define DECODE_BACKUPS		   2

/* The frame itself is the only thing that zcbor needs to go back to when encoding. One more for each nested list, in
 * case zcbor is built in canonical mode.
 */
#define ENCODE_BACKUPS		   3

#define CBOR_MAJOR_TYPE(byte)	   ((byte) >> 5)
#define CBOR_ADDITIONAL_INFO(byte) ((byte) & 0x1f)
#define CBOR_BYTE_STRING	   2

const char *ocre_ipc_strcommand(uint32_t command)
{
	switch (command) {
		case OCRE_IPC_CREATE_CONTAINER:
			return "create container";
		case OCRE_IPC_GET_CONTAINER:
			return "get container";
		case OCRE_IPC_REMOVE_CONTAINER:
			return "remove container";
		case OCRE_IPC_GET_CONTAINER_COUNT:
			return "get container count";
		case OCRE_IPC_GET_CONTAINERS:
			return "get containers";
		case OCRE_IPC_GET_WORKING_DIRECTORY:
			return "get working directory";
		case OCRE_IPC_CONTAINER_START:
			return "start container";
		case OCRE_IPC_CONTAINER_GET_STATUS:
			return "get container status";
		case OCRE_IPC_CONTAINER_GET_IMAGE:
			return "get container image";
		case OCRE_IPC_CONTAINER_IS_DETACHED:
			return "is container detached";
		case OCRE_IPC_CONTAINER_PAUSE:
			return "pause container";
		case OCRE_IPC_CONTAINER_UNPAUSE:
			return "unpause container";
		case OCRE_IPC_CONTAINER_STOP:
			return "stop container";
		case OCRE_IPC_CONTAINER_KILL:
			return "kill container";
		case OCRE_IPC_CONTAINER_WAIT:
			return "wait for container";
		case OCRE_IPC_CONTAINER_ATTACH:
			return "attach to container";
		case OCRE_IPC_REMOVE_VOLUME:
			return "remove volume";
		case OCRE_IPC_REMOVE_IMAGE:
			return "remove image";
		case OCRE_IPC_GET_IMAGES:
			return "get images";
		case OCRE_IPC_GET_VOLUMES:
			return "get volumes";
		case OCRE_IPC_PULL_IMAGE:
			return "pull image";
		case OCRE_IPC_CONTAINER_LOGS:
			return "container logs";
		default:
			return "unknown command";
	}
}

const char *ocre_ipc_strerror(uint32_t error)
{
	switch (error) {
		case OCRE_IPC_OK:
			return "success";
		case OCRE_IPC_ERROR_MALFORMED:
			return "malformed message";
		case OCRE_IPC_ERROR_VERSION:
			return "the other side uses another version of the protocol";
		case OCRE_IPC_ERROR_COMMAND:
			return "unknown command";
		case OCRE_IPC_ERROR_NOT_FOUND:
			return "container not found";
		case OCRE_IPC_ERROR_FAILED:
			return "operation failed";
		case OCRE_IPC_ERROR_TOO_LARGE:
			return "message too large";
		case OCRE_IPC_ERROR_NO_MEMORY:
			return "out of memory";
		default:
			return "unknown error";
	}
}

int ocre_ipc_frame_decode(const uint8_t *data, size_t len, size_t *offset, size_t *message_len)
{
	if (len == 0) {
		return 0;
	}

	if (CBOR_MAJOR_TYPE(data[0]) != CBOR_BYTE_STRING) {
		return -1;
	}

	uint8_t info = CBOR_ADDITIONAL_INFO(data[0]);
	size_t length_size;

	if (info < 24) {
		length_size = 0;
	} else if (info == 24) {
		length_size = 1;
	} else if (info == 25) {
		length_size = 2;
	} else {
		/* Larger than OCRE_IPC_MESSAGE_MAX or indefinite length */
		return -1;
	}

	if (len < 1 + length_size) {
		return 0;
	}

	size_t value = length_size ? 0 : info;
	for (size_t i = 0; i < length_size; i++) {
		value = (value << 8) | data[1 + i];
	}

	*offset = 1 + length_size;
	*message_len = value;

	return len - *offset >= value ? 1 : 0;
}

void ocre_ipc_strings_free(char **strings)
{
	for (char **s = strings; s && *s; s++) {
		free(*s);
	}

	free(strings);
}

/* Encoding helpers */

static bool put_string(zcbor_state_t *state, const char *string)
{
	if (!string) {
		return zcbor_nil_put(state, NULL);
	}

	return zcbor_tstr_encode_ptr(state, string, strlen(string));
}

static bool put_strings(zcbor_state_t *state, char *const *strings)
{
	if (!strings) {
		return zcbor_nil_put(state, NULL);
	}

	size_t count = 0;
	while (strings[count]) {
		count++;
	}

	if (!zcbor_list_start_encode(state, count)) {
		return false;
	}

	for (size_t i = 0; i < count; i++) {
		if (!put_string(state, strings[i])) {
			return false;
		}
	}

	return zcbor_list_end_encode(state, count);
}

static bool put_request(zcbor_state_t *state, const struct ocre_ipc_request *request)
{
	if (!zcbor_uint32_put(state, OCRE_IPC_VERSION) || !zcbor_uint32_put(state, request->command) ||
	    !put_string(state, request->id)) {
		return false;
	}

	switch (request->command) {
		case OCRE_IPC_CREATE_CONTAINER:
			return put_string(state, request->image) && put_string(state, request->runtime) &&
			       zcbor_bool_put(state, request->detached) &&
			       zcbor_bool_put(state, request->auto_remove) &&
			       zcbor_bool_put(state, request->interactive) && put_string(state, request->restart) &&
			       put_strings(state, request->argv) && put_strings(state, request->envp) &&
			       put_strings(state, request->capabilities) && put_strings(state, request->mounts) &&
			       put_strings(state, request->devices);
		case OCRE_IPC_GET_CONTAINERS:
			return zcbor_int32_put(state, request->max_size);
		case OCRE_IPC_PULL_IMAGE:
			return put_string(state, request->url);
		case OCRE_IPC_CONTAINER_LOGS:
			return zcbor_bool_put(state, request->follow);
		case OCRE_IPC_CONTAINER_START:
			for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
				if (!zcbor_bool_put(state, request->explicit_stdio[i])) {
					return false;
				}
			}
			return true;
		default:
			return true;
	}
}

static bool put_response(zcbor_state_t *state, const struct ocre_ipc_response *response)
{
	return zcbor_uint32_put(state, OCRE_IPC_VERSION) && zcbor_uint32_put(state, response->command) &&
	       zcbor_uint32_put(state, response->error) && zcbor_int32_put(state, response->result) &&
	       put_string(state, response->string) && put_strings(state, response->strings);
}

/* Encodes either the request or the response, whichever is not NULL */
static enum ocre_ipc_error encode(const struct ocre_ipc_request *request, const struct ocre_ipc_response *response,
				  uint8_t **frame, size_t *len)
{
	/* The number of elements is only a hint for the size of the header of the list */
	const size_t max_elements = 10;

	uint8_t *buffer = malloc(OCRE_IPC_FRAME_MAX);
	if (!buffer) {
		return OCRE_IPC_ERROR_NO_MEMORY;
	}

	ZCBOR_STATE_E(state, ENCODE_BACKUPS, buffer, OCRE_IPC_FRAME_MAX, 1);

	bool success = zcbor_bstr_start_encode(state) && zcbor_list_start_encode(state, max_elements) &&
		       ((request && put_request(state, request)) || (response && put_response(state, response))) &&
		       zcbor_list_end_encode(state, max_elements) && zcbor_bstr_end_encode(state, NULL);
	if (!success) {
		/* We control the structure of the message, so it can only fail for the lack of space */
		free(buffer);
		return OCRE_IPC_ERROR_TOO_LARGE;
	}

	*frame = buffer;
	*len = state->payload - buffer;

	return OCRE_IPC_OK;
}

enum ocre_ipc_error ocre_ipc_request_encode(const struct ocre_ipc_request *request, uint8_t **frame, size_t *len)
{
	return encode(request, NULL, frame, len);
}

enum ocre_ipc_error ocre_ipc_response_encode(const struct ocre_ipc_response *response, uint8_t **frame, size_t *len)
{
	return encode(NULL, response, frame, len);
}

/* Decoding helpers. These return OCRE_IPC_OK on success. */

static enum ocre_ipc_error check(bool success)
{
	return success ? OCRE_IPC_OK : OCRE_IPC_ERROR_MALFORMED;
}

static bool get_nil(zcbor_state_t *state)
{
	if (zcbor_nil_expect(state, NULL)) {
		return true;
	}

	/* It is something else. Not an error. */

	zcbor_pop_error(state);

	return false;
}

static enum ocre_ipc_error get_string(zcbor_state_t *state, char **string)
{
	struct zcbor_string value;

	if (!zcbor_tstr_decode(state, &value)) {
		return OCRE_IPC_ERROR_MALFORMED;
	}

	/* It has to be representable as a C string */

	if (value.len && memchr(value.value, '\0', value.len)) {
		return OCRE_IPC_ERROR_MALFORMED;
	}

	*string = malloc(value.len + 1);
	if (!*string) {
		return OCRE_IPC_ERROR_NO_MEMORY;
	}

	memcpy(*string, value.value, value.len);
	(*string)[value.len] = '\0';

	return OCRE_IPC_OK;
}

static enum ocre_ipc_error get_string_or_nil(zcbor_state_t *state, char **string)
{
	return get_nil(state) ? OCRE_IPC_OK : get_string(state, string);
}

static enum ocre_ipc_error get_strings_or_nil(zcbor_state_t *state, char ***strings)
{
	if (get_nil(state)) {
		return OCRE_IPC_OK;
	}

	if (!zcbor_list_start_decode(state)) {
		return OCRE_IPC_ERROR_MALFORMED;
	}

	size_t count = 0;
	size_t capacity = 8;

	char **array = calloc(capacity, sizeof(char *));
	if (!array) {
		return OCRE_IPC_ERROR_NO_MEMORY;
	}

	enum ocre_ipc_error error;

	while (!zcbor_array_at_end(state)) {
		/* Always keep room for the terminator */

		if (count + 1 == capacity) {
			char **new_array = realloc(array, 2 * capacity * sizeof(char *));
			if (!new_array) {
				error = OCRE_IPC_ERROR_NO_MEMORY;
				goto error;
			}

			array = new_array;
			capacity *= 2;
		}

		error = get_string(state, &array[count]);
		if (error) {
			goto error;
		}

		array[++count] = NULL;
	}

	if (!zcbor_list_end_decode(state)) {
		error = OCRE_IPC_ERROR_MALFORMED;
		goto error;
	}

	*strings = array;

	return OCRE_IPC_OK;

error:
	array[count] = NULL;
	ocre_ipc_strings_free(array);

	return error;
}

/* Every message starts with a version, which defines the meaning of the rest */
static enum ocre_ipc_error get_start(zcbor_state_t *state, uint32_t *command)
{
	uint32_t version;

	if (!zcbor_list_start_decode(state) || !zcbor_uint32_decode(state, &version)) {
		return OCRE_IPC_ERROR_MALFORMED;
	}

	if (version != OCRE_IPC_VERSION) {
		return OCRE_IPC_ERROR_VERSION;
	}

	return check(zcbor_uint32_decode(state, command));
}

static enum ocre_ipc_error get_end(zcbor_state_t *state)
{
	return check(zcbor_list_end_decode(state) && zcbor_payload_at_end(state));
}

static enum ocre_ipc_error get_create_parameters(zcbor_state_t *state, struct ocre_ipc_request *request)
{
	enum ocre_ipc_error error;

	if ((error = get_string_or_nil(state, &request->image)) ||
	    (error = get_string_or_nil(state, &request->runtime)) ||
	    (error = check(zcbor_bool_decode(state, &request->detached))) ||
	    (error = check(zcbor_bool_decode(state, &request->auto_remove))) ||
	    (error = check(zcbor_bool_decode(state, &request->interactive))) ||
	    (error = get_string_or_nil(state, &request->restart)) ||
	    (error = get_strings_or_nil(state, &request->argv)) ||
	    (error = get_strings_or_nil(state, &request->envp)) ||
	    (error = get_strings_or_nil(state, &request->capabilities)) ||
	    (error = get_strings_or_nil(state, &request->mounts)) ||
	    (error = get_strings_or_nil(state, &request->devices))) {
		return error;
	}

	return OCRE_IPC_OK;
}

static enum ocre_ipc_error get_parameters(zcbor_state_t *state, struct ocre_ipc_request *request)
{
	switch (request->command) {
		case OCRE_IPC_CREATE_CONTAINER:
			return get_create_parameters(state, request);
		case OCRE_IPC_GET_CONTAINERS:
			return check(zcbor_int32_decode(state, &request->max_size));
		case OCRE_IPC_PULL_IMAGE:
			return get_string(state, &request->url);
		case OCRE_IPC_CONTAINER_LOGS:
			return check(zcbor_bool_decode(state, &request->follow));
		case OCRE_IPC_CONTAINER_START:
			for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
				if (!zcbor_bool_decode(state, &request->explicit_stdio[i])) {
					return OCRE_IPC_ERROR_MALFORMED;
				}
			}
			return OCRE_IPC_OK;
		case OCRE_IPC_GET_CONTAINER_COUNT:
		case OCRE_IPC_GET_WORKING_DIRECTORY:
			return OCRE_IPC_OK;
		case OCRE_IPC_GET_CONTAINER:
		case OCRE_IPC_REMOVE_CONTAINER:
		case OCRE_IPC_CONTAINER_GET_STATUS:
		case OCRE_IPC_CONTAINER_GET_IMAGE:
		case OCRE_IPC_CONTAINER_IS_DETACHED:
		case OCRE_IPC_CONTAINER_PAUSE:
		case OCRE_IPC_CONTAINER_UNPAUSE:
		case OCRE_IPC_CONTAINER_STOP:
		case OCRE_IPC_CONTAINER_KILL:
		case OCRE_IPC_CONTAINER_WAIT:
		case OCRE_IPC_CONTAINER_ATTACH:
		case OCRE_IPC_REMOVE_VOLUME:
		case OCRE_IPC_REMOVE_IMAGE:
		case OCRE_IPC_GET_IMAGES:
		case OCRE_IPC_GET_VOLUMES:
			return OCRE_IPC_OK;
		default:
			return OCRE_IPC_ERROR_COMMAND;
	}
}

static bool needs_id(uint32_t command)
{
	switch (command) {
		case OCRE_IPC_CREATE_CONTAINER:
		case OCRE_IPC_GET_CONTAINER_COUNT:
		case OCRE_IPC_GET_CONTAINERS:
		case OCRE_IPC_GET_WORKING_DIRECTORY:
		case OCRE_IPC_GET_IMAGES:
		case OCRE_IPC_GET_VOLUMES:
			return false;
		default:
			return true;
	}
}

enum ocre_ipc_error ocre_ipc_request_decode(const uint8_t *message, size_t len, struct ocre_ipc_request *request)
{
	enum ocre_ipc_error error;

	memset(request, 0, sizeof(*request));

	ZCBOR_STATE_D(state, DECODE_BACKUPS, message, len, 1, 0);

	if ((error = get_start(state, &request->command)) || (error = get_string_or_nil(state, &request->id)) ||
	    (error = get_parameters(state, request)) || (error = get_end(state))) {
		return error;
	}

	return check(request->id || !needs_id(request->command));
}

void ocre_ipc_request_clear(struct ocre_ipc_request *request)
{
	free(request->id);
	free(request->image);
	free(request->runtime);
	free(request->restart);
	free(request->url);
	ocre_ipc_strings_free(request->argv);
	ocre_ipc_strings_free(request->envp);
	ocre_ipc_strings_free(request->capabilities);
	ocre_ipc_strings_free(request->mounts);
	ocre_ipc_strings_free(request->devices);

	memset(request, 0, sizeof(*request));
}

enum ocre_ipc_error ocre_ipc_response_decode(const uint8_t *message, size_t len, struct ocre_ipc_response *response)
{
	enum ocre_ipc_error error;

	memset(response, 0, sizeof(*response));

	ZCBOR_STATE_D(state, DECODE_BACKUPS, message, len, 1, 0);

	if ((error = get_start(state, &response->command)) ||
	    (error = check(zcbor_uint32_decode(state, &response->error) &&
			   zcbor_int32_decode(state, &response->result))) ||
	    (error = get_string_or_nil(state, &response->string)) ||
	    (error = get_strings_or_nil(state, &response->strings)) || (error = get_end(state))) {
		return error;
	}

	return OCRE_IPC_OK;
}

void ocre_ipc_response_clear(struct ocre_ipc_response *response)
{
	free(response->string);
	ocre_ipc_strings_free(response->strings);

	memset(response, 0, sizeof(*response));
}
