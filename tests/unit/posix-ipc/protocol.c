/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <unity.h>

#include <ocre/ipc/protocol.h>

#include "fail_alloc.h"

static uint8_t *frame;
static size_t frame_len;
static struct ocre_ipc_request request;
static struct ocre_ipc_response response;

void setUp(void)
{
	frame = NULL;
	frame_len = 0;
	memset(&request, 0, sizeof(request));
	memset(&response, 0, sizeof(response));
}

void tearDown(void)
{
	free(frame);
	ocre_ipc_request_clear(&request);
	ocre_ipc_response_clear(&response);
}

/* Copy to the heap, with the exact size, so the address sanitizer catches any read beyond the end */
static uint8_t *copy(const uint8_t *data, size_t len)
{
	uint8_t *ret = malloc(len ? len : 1);
	TEST_ASSERT_NOT_NULL(ret);
	memcpy(ret, data, len);

	return ret;
}

static enum ocre_ipc_error decode_request(const uint8_t *data, size_t len)
{
	uint8_t *message = copy(data, len);
	enum ocre_ipc_error error = ocre_ipc_request_decode(message, len, &request);
	free(message);

	return error;
}

static enum ocre_ipc_error decode_response(const uint8_t *data, size_t len)
{
	uint8_t *message = copy(data, len);
	enum ocre_ipc_error error = ocre_ipc_response_decode(message, len, &response);
	free(message);

	return error;
}

static void round_trip_request(const struct ocre_ipc_request *in)
{
	size_t offset, len;

	TEST_ASSERT_EQUAL(OCRE_IPC_OK, ocre_ipc_request_encode(in, &frame, &frame_len));
	TEST_ASSERT_EQUAL_INT(1, ocre_ipc_frame_decode(frame, frame_len, &offset, &len));
	TEST_ASSERT_EQUAL_size_t(frame_len, offset + len);
	TEST_ASSERT_EQUAL(OCRE_IPC_OK, decode_request(frame + offset, len));
	TEST_ASSERT_EQUAL_UINT32(in->command, request.command);
}

static void round_trip_response(const struct ocre_ipc_response *in)
{
	size_t offset, len;

	TEST_ASSERT_EQUAL(OCRE_IPC_OK, ocre_ipc_response_encode(in, &frame, &frame_len));
	TEST_ASSERT_EQUAL_INT(1, ocre_ipc_frame_decode(frame, frame_len, &offset, &len));
	TEST_ASSERT_EQUAL_size_t(frame_len, offset + len);
	TEST_ASSERT_EQUAL(OCRE_IPC_OK, decode_response(frame + offset, len));
}

static void assert_equal_strings(char *const *expected, char *const *actual)
{
	size_t i;

	TEST_ASSERT_NOT_NULL(actual);

	for (i = 0; expected[i]; i++) {
		TEST_ASSERT_NOT_NULL(actual[i]);
		TEST_ASSERT_EQUAL_STRING(expected[i], actual[i]);
	}

	TEST_ASSERT_NULL(actual[i]);
}

/* Frames */

void test_frame_known_encoding(void)
{
	/* This is the wire format. If this test fails, OCRE_IPC_VERSION has to be incremented. */

	static const uint8_t expected[] = {
		0x47,		  /* 7 bytes */
		0x9f,		  /* list */
		OCRE_IPC_VERSION, /* version */
		0x02,		  /* OCRE_IPC_GET_CONTAINER */
		0x62,
		'i',
		'd',  /* "id" */
		0xff, /* end of list */
	};

	const struct ocre_ipc_request in = {.command = OCRE_IPC_GET_CONTAINER, .id = "id"};

	TEST_ASSERT_EQUAL(OCRE_IPC_OK, ocre_ipc_request_encode(&in, &frame, &frame_len));
	TEST_ASSERT_EQUAL_size_t(sizeof(expected), frame_len);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, frame, sizeof(expected));
}

void test_frame_partial(void)
{
	/* Large enough to need a 16-bit length */

	char id[1000];
	memset(id, 'a', sizeof(id) - 1);
	id[sizeof(id) - 1] = '\0';

	const struct ocre_ipc_request in = {.command = OCRE_IPC_GET_CONTAINER, .id = id};

	TEST_ASSERT_EQUAL(OCRE_IPC_OK, ocre_ipc_request_encode(&in, &frame, &frame_len));

	size_t offset, len;

	for (size_t i = 0; i < frame_len; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_ipc_frame_decode(frame, i, &offset, &len));
	}

	TEST_ASSERT_EQUAL_INT(1, ocre_ipc_frame_decode(frame, frame_len, &offset, &len));
}

void test_frame_trailing_bytes(void)
{
	const uint8_t data[] = {0x42, 0x01, 0x02, 0x03};
	size_t offset, len;

	TEST_ASSERT_EQUAL_INT(1, ocre_ipc_frame_decode(data, sizeof(data), &offset, &len));
	TEST_ASSERT_EQUAL_size_t(1, offset);
	TEST_ASSERT_EQUAL_size_t(2, len);
}

void test_frame_invalid(void)
{
	size_t offset, len;

	/* Not a byte string, 32-bit length, 64-bit length, reserved, indefinite length */

	const uint8_t invalid[] = {0x01, 0x81, 0x61, 0x5a, 0x5b, 0x5c, 0x5f, 0xff};

	for (size_t i = 0; i < sizeof(invalid); i++) {
		TEST_ASSERT_LESS_THAN_INT(0, ocre_ipc_frame_decode(&invalid[i], 1, &offset, &len));
	}
}

/* Requests */

void test_request_id_commands(void)
{
	const uint32_t commands[] = {
		OCRE_IPC_GET_CONTAINER,	       OCRE_IPC_REMOVE_CONTAINER,    OCRE_IPC_CONTAINER_START,
		OCRE_IPC_CONTAINER_GET_STATUS, OCRE_IPC_CONTAINER_GET_IMAGE, OCRE_IPC_CONTAINER_IS_DETACHED,
		OCRE_IPC_CONTAINER_PAUSE,      OCRE_IPC_CONTAINER_UNPAUSE,   OCRE_IPC_CONTAINER_STOP,
		OCRE_IPC_CONTAINER_KILL,       OCRE_IPC_CONTAINER_WAIT,	     OCRE_IPC_CONTAINER_ATTACH,
		OCRE_IPC_REMOVE_VOLUME,	       OCRE_IPC_REMOVE_IMAGE,
	};

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		struct ocre_ipc_request in = {.command = commands[i], .id = "my-id"};

		round_trip_request(&in);
		TEST_ASSERT_EQUAL_STRING("my-id", request.id);

		tearDown();
		setUp();

		/* These do not make sense without an ID */

		size_t offset, len;

		in.id = NULL;
		TEST_ASSERT_EQUAL(OCRE_IPC_OK, ocre_ipc_request_encode(&in, &frame, &frame_len));
		TEST_ASSERT_EQUAL_INT(1, ocre_ipc_frame_decode(frame, frame_len, &offset, &len));
		TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, decode_request(frame + offset, len));

		tearDown();
		setUp();
	}
}

void test_request_optional_id_commands(void)
{
	const uint32_t commands[] = {OCRE_IPC_GET_CONTAINER_COUNT, OCRE_IPC_GET_WORKING_DIRECTORY, OCRE_IPC_GET_IMAGES,
				     OCRE_IPC_GET_VOLUMES};

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		struct ocre_ipc_request in = {.command = commands[i]};

		round_trip_request(&in);
		TEST_ASSERT_NULL(request.id);

		tearDown();
		setUp();

		in.id = "image.wasm";
		round_trip_request(&in);
		TEST_ASSERT_EQUAL_STRING("image.wasm", request.id);

		tearDown();
		setUp();
	}
}

void test_request_create_minimal(void)
{
	const struct ocre_ipc_request in = {.command = OCRE_IPC_CREATE_CONTAINER, .image = "image.wasm"};

	round_trip_request(&in);
	TEST_ASSERT_NULL(request.id);
	TEST_ASSERT_EQUAL_STRING("image.wasm", request.image);
	TEST_ASSERT_NULL(request.runtime);
	TEST_ASSERT_FALSE(request.detached);
	TEST_ASSERT_FALSE(request.auto_remove);
	TEST_ASSERT_FALSE(request.interactive);
	TEST_ASSERT_NULL(request.restart);
	TEST_ASSERT_NULL(request.argv);
	TEST_ASSERT_NULL(request.envp);
	TEST_ASSERT_NULL(request.capabilities);
	TEST_ASSERT_NULL(request.mounts);
	TEST_ASSERT_NULL(request.devices);
}

void test_request_create_full(void)
{
	const struct ocre_ipc_request in = {
		.command = OCRE_IPC_CREATE_CONTAINER,
		.id = "id",
		.image = "image.wasm",
		.runtime = "wamr/wasip1",
		.detached = true,
		.auto_remove = true,
		.interactive = true,
		.restart = "always",
		.argv = (char *[]){"a", "", "c", "d", "e", "f", "g", "h", "i", "j", NULL},
		.envp = (char *[]){"A=B", NULL},
		.capabilities = (char *[]){NULL},
		.mounts = (char *[]){"/a:/b", "/c:/d", NULL},
		.devices = (char *[]){"/dev/null=null", NULL},
	};

	round_trip_request(&in);
	TEST_ASSERT_EQUAL_STRING("id", request.id);
	TEST_ASSERT_EQUAL_STRING("wamr/wasip1", request.runtime);
	TEST_ASSERT_TRUE(request.detached);
	TEST_ASSERT_TRUE(request.auto_remove);
	TEST_ASSERT_TRUE(request.interactive);
	TEST_ASSERT_EQUAL_STRING("always", request.restart);
	assert_equal_strings(in.argv, request.argv);
	assert_equal_strings(in.envp, request.envp);
	assert_equal_strings(in.capabilities, request.capabilities);
	assert_equal_strings(in.mounts, request.mounts);
	assert_equal_strings(in.devices, request.devices);
}

/* Fail each of the allocations until there is nothing else to fail. The sanitizer checks that nothing is leaked. */
void test_request_without_memory(void)
{
	const struct ocre_ipc_request in = {
		.command = OCRE_IPC_CREATE_CONTAINER,
		.id = "id",
		.image = "image.wasm",
		.argv = (char *[]){"a", "b", "c", "d", "e", "f", "g", "h", "i", "j", NULL},
		.envp = (char *[]){"A=B", NULL},
	};
	size_t offset, len;
	int n;

	fail_alloc_start(1);
	enum ocre_ipc_error error = ocre_ipc_request_encode(&in, &frame, &frame_len);
	TEST_ASSERT_TRUE(fail_alloc_stop());
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_NO_MEMORY, error);

	TEST_ASSERT_EQUAL(OCRE_IPC_OK, ocre_ipc_request_encode(&in, &frame, &frame_len));
	TEST_ASSERT_EQUAL_INT(1, ocre_ipc_frame_decode(frame, frame_len, &offset, &len));

	for (n = 1;; n++) {
		fail_alloc_start(n);
		error = ocre_ipc_request_decode(frame + offset, len, &request);

		if (!fail_alloc_stop()) {
			break;
		}

		TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_NO_MEMORY, error);
		ocre_ipc_request_clear(&request);
	}

	TEST_ASSERT_GREATER_THAN_INT(10, n);
	TEST_ASSERT_EQUAL(OCRE_IPC_OK, error);
	assert_equal_strings(in.argv, request.argv);
}

void test_request_get_containers(void)
{
	const struct ocre_ipc_request in = {.command = OCRE_IPC_GET_CONTAINERS, .max_size = 12345};

	round_trip_request(&in);
	TEST_ASSERT_EQUAL_INT32(12345, request.max_size);
}

void test_request_pull(void)
{
	size_t offset, len;
	struct ocre_ipc_request in = {.command = OCRE_IPC_PULL_IMAGE, .id = "a.wasm", .url = "http://host/a.wasm"};

	round_trip_request(&in);
	TEST_ASSERT_EQUAL_STRING("a.wasm", request.id);
	TEST_ASSERT_EQUAL_STRING("http://host/a.wasm", request.url);

	/* Both are needed */

	for (int i = 0; i < 2; i++) {
		tearDown();
		setUp();

		in.id = i ? NULL : "a.wasm";
		in.url = i ? "http://host/a.wasm" : NULL;
		TEST_ASSERT_EQUAL(OCRE_IPC_OK, ocre_ipc_request_encode(&in, &frame, &frame_len));
		TEST_ASSERT_EQUAL_INT(1, ocre_ipc_frame_decode(frame, frame_len, &offset, &len));
		TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, decode_request(frame + offset, len));
	}
}

void test_request_logs(void)
{
	for (int i = 0; i < 2; i++) {
		const struct ocre_ipc_request in = {.command = OCRE_IPC_CONTAINER_LOGS, .id = "id", .follow = i};

		round_trip_request(&in);
		TEST_ASSERT_EQUAL_STRING("id", request.id);
		TEST_ASSERT_EQUAL(i, request.follow);
		tearDown();
		setUp();
	}
}

void test_request_start(void)
{
	const struct ocre_ipc_request in = {
		.command = OCRE_IPC_CONTAINER_START, .id = "id", .explicit_stdio = {false, true, false}};

	round_trip_request(&in);
	TEST_ASSERT_FALSE(request.explicit_stdio[0]);
	TEST_ASSERT_TRUE(request.explicit_stdio[1]);
	TEST_ASSERT_FALSE(request.explicit_stdio[2]);
}

void test_request_size_limit(void)
{
	/* Find the largest string that fits, and check that it is delivered intact */

	static char id[OCRE_IPC_MESSAGE_MAX + 2];
	memset(id, 'a', sizeof(id) - 1);

	struct ocre_ipc_request in = {.command = OCRE_IPC_GET_CONTAINER, .id = id};

	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_TOO_LARGE, ocre_ipc_request_encode(&in, &frame, &frame_len));

	/* list, version, command, 3 bytes of string header, end of list */

	id[OCRE_IPC_MESSAGE_MAX - 6] = '\0';
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_TOO_LARGE, ocre_ipc_request_encode(&in, &frame, &frame_len));

	id[OCRE_IPC_MESSAGE_MAX - 7] = '\0';
	round_trip_request(&in);
	TEST_ASSERT_EQUAL_size_t(OCRE_IPC_FRAME_MAX, frame_len);
	TEST_ASSERT_EQUAL_STRING(id, request.id);
}

void test_request_version_mismatch(void)
{
	/* The rest of the message is meaningless */

	const uint8_t message[] = {0x9f, OCRE_IPC_VERSION + 1, 0xf6, 0xff};

	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_VERSION, decode_request(message, sizeof(message)));
}

void test_request_unknown_command(void)
{
	const uint8_t message[] = {0x9f, OCRE_IPC_VERSION, 0x18, 0xee, 0xf6, 0xff};

	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_COMMAND, decode_request(message, sizeof(message)));
}

void test_request_malformed(void)
{
	const uint8_t empty[] = {0x80};
	const uint8_t not_a_list[] = {OCRE_IPC_VERSION, 0x04, 0xf6};
	const uint8_t wrong_type[] = {0x9f, OCRE_IPC_VERSION, 0x02, 0x05, 0xff};
	const uint8_t too_many_elements[] = {0x9f, OCRE_IPC_VERSION, 0x04, 0xf6, 0x00, 0xff};
	const uint8_t trailing[] = {0x9f, OCRE_IPC_VERSION, 0x04, 0xf6, 0xff, 0x00};
	const uint8_t nul_in_string[] = {0x9f, OCRE_IPC_VERSION, 0x02, 0x63, 'a', 0x00, 'b', 0xff};
	const uint8_t string_too_long[] = {0x9f, OCRE_IPC_VERSION, 0x02, 0x79, 0xff, 0xff, 'a', 0xff};

	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, decode_request(empty, 0));
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, decode_request(empty, sizeof(empty)));
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, decode_request(not_a_list, sizeof(not_a_list)));
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, decode_request(wrong_type, sizeof(wrong_type)));
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, decode_request(too_many_elements, sizeof(too_many_elements)));
	ocre_ipc_request_clear(&request);
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, decode_request(trailing, sizeof(trailing)));
	ocre_ipc_request_clear(&request);
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, decode_request(nul_in_string, sizeof(nul_in_string)));
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, decode_request(string_too_long, sizeof(string_too_long)));
}

void test_request_corrupted(void)
{
	/* Whatever we receive, we must not crash, leak, or read out of bounds. The sanitizers do the actual checks. */

	const struct ocre_ipc_request in = {
		.command = OCRE_IPC_CREATE_CONTAINER,
		.id = "id",
		.image = "image.wasm",
		.runtime = "wamr/wasip1",
		.argv = (char *[]){"a", "b", NULL},
		.envp = (char *[]){"A=B", NULL},
		.mounts = (char *[]){"/a:/b", NULL},
		.devices = (char *[]){"/c=null", NULL},
	};

	size_t offset, len;

	TEST_ASSERT_EQUAL(OCRE_IPC_OK, ocre_ipc_request_encode(&in, &frame, &frame_len));
	TEST_ASSERT_EQUAL_INT(1, ocre_ipc_frame_decode(frame, frame_len, &offset, &len));

	uint8_t *message = frame + offset;

	/* Truncated */

	for (size_t i = 0; i < len; i++) {
		TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, decode_request(message, i));
		ocre_ipc_request_clear(&request);
	}

	/* Every possible value on every position */

	for (size_t i = 0; i < len; i++) {
		uint8_t original = message[i];

		for (int value = 0; value <= UINT8_MAX; value++) {
			message[i] = value;
			decode_request(message, len);
			ocre_ipc_request_clear(&request);
			decode_response(message, len);
			ocre_ipc_response_clear(&response);
		}

		message[i] = original;
	}
}

/* Responses */

void test_response_result(void)
{
	const int32_t results[] = {0, 1, -1, INT32_MAX, INT32_MIN};

	for (size_t i = 0; i < sizeof(results) / sizeof(results[0]); i++) {
		const struct ocre_ipc_response in = {.command = OCRE_IPC_CONTAINER_WAIT, .result = results[i]};

		round_trip_response(&in);
		TEST_ASSERT_EQUAL_UINT32(OCRE_IPC_CONTAINER_WAIT, response.command);
		TEST_ASSERT_EQUAL_UINT32(OCRE_IPC_OK, response.error);
		TEST_ASSERT_EQUAL_INT32(results[i], response.result);
		TEST_ASSERT_NULL(response.string);
		TEST_ASSERT_NULL(response.strings);

		tearDown();
		setUp();
	}
}

void test_response_strings(void)
{
	const struct ocre_ipc_response in = {
		.command = OCRE_IPC_GET_CONTAINERS,
		.result = 2,
		.string = "string",
		.strings = (char *[]){"one", "two", NULL},
	};

	round_trip_response(&in);
	TEST_ASSERT_EQUAL_STRING("string", response.string);
	assert_equal_strings(in.strings, response.strings);
}

void test_response_error(void)
{
	const struct ocre_ipc_response in = {.command = OCRE_IPC_CONTAINER_KILL, .error = OCRE_IPC_ERROR_NOT_FOUND};

	round_trip_response(&in);
	TEST_ASSERT_EQUAL_UINT32(OCRE_IPC_ERROR_NOT_FOUND, response.error);
	TEST_ASSERT_EQUAL_STRING("container not found", ocre_ipc_strerror(response.error));
}

void test_command_names(void)
{
	/* If there is a new command, it needs a name */

	for (uint32_t command = OCRE_IPC_CREATE_CONTAINER; command <= OCRE_IPC_CONTAINER_LOGS; command++) {
		TEST_ASSERT_NOT_EQUAL_MESSAGE(0, strcmp("unknown command", ocre_ipc_strcommand(command)),
					      "A command has no name");
	}

	TEST_ASSERT_EQUAL_STRING("wait for container", ocre_ipc_strcommand(OCRE_IPC_CONTAINER_WAIT));
	TEST_ASSERT_EQUAL_STRING("pull image", ocre_ipc_strcommand(OCRE_IPC_PULL_IMAGE));
	TEST_ASSERT_EQUAL_STRING("unknown command", ocre_ipc_strcommand(0));
	TEST_ASSERT_EQUAL_STRING("unknown command", ocre_ipc_strcommand(OCRE_IPC_CONTAINER_LOGS + 1));
}

void test_response_malformed(void)
{
	const uint8_t message[] = {0x9f, OCRE_IPC_VERSION, 0x04, 0xff};
	const uint8_t version[] = {0x9f, OCRE_IPC_VERSION + 1, 0x04, 0xff};

	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, decode_response(message, sizeof(message)));
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_VERSION, decode_response(version, sizeof(version)));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_frame_known_encoding);
	RUN_TEST(test_frame_partial);
	RUN_TEST(test_frame_trailing_bytes);
	RUN_TEST(test_frame_invalid);
	RUN_TEST(test_request_id_commands);
	RUN_TEST(test_request_optional_id_commands);
	RUN_TEST(test_request_create_minimal);
	RUN_TEST(test_request_create_full);
	RUN_TEST(test_request_without_memory);
	RUN_TEST(test_request_get_containers);
	RUN_TEST(test_request_pull);
	RUN_TEST(test_request_logs);
	RUN_TEST(test_request_start);
	RUN_TEST(test_request_size_limit);
	RUN_TEST(test_request_version_mismatch);
	RUN_TEST(test_request_unknown_command);
	RUN_TEST(test_request_malformed);
	RUN_TEST(test_request_corrupted);
	RUN_TEST(test_response_result);
	RUN_TEST(test_response_strings);
	RUN_TEST(test_response_error);
	RUN_TEST(test_command_names);
	RUN_TEST(test_response_malformed);
	return UNITY_END();
}
