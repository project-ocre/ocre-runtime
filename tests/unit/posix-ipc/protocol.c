/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Messages of the IPC, as defined in <ocre/ipc/protocol.h> and in docs/how-it-works/ControlProtocol.md */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <unity.h>

#include <ocre/ipc/protocol.h>

#include "fail_alloc.h"
#include "files.h"

static char *page; /* Once a test has read it */
static char *data;
static size_t data_len;
static struct ocre_ipc_message message;
static struct ocre_ipc_message decoded;

void setUp(void)
{
	data = NULL;
	data_len = 0;
	message = (struct ocre_ipc_message){0};
	decoded = (struct ocre_ipc_message){0};
}

void tearDown(void)
{
	fail_alloc_stop();
	free(data);
	free(page);
	page = NULL;
	ocre_ipc_clear(&message);
	ocre_ipc_clear(&decoded);
}

/* Decode a copy on the heap with the exact size, so the address sanitizer catches any read beyond the end */
static enum ocre_ipc_error decode(const char *bytes, size_t len, bool answer)
{
	char *copy = malloc(len);

	if (len) {
		TEST_ASSERT_NOT_NULL(copy);
		memcpy(copy, bytes, len);
	}

	ocre_ipc_clear(&decoded);
	enum ocre_ipc_error error = ocre_ipc_decode(copy, len, answer, &decoded);
	free(copy);

	return error;
}

static enum ocre_ipc_error decode_text(const char *text, bool answer)
{
	return decode(text, strlen(text), answer);
}

/* What is refused is the answer that tells why */
static void assert_refused(enum ocre_ipc_error error, const char *reason, const char *request)
{
	TEST_ASSERT_EQUAL_MESSAGE(error, decode_text(request, false), request);
	TEST_ASSERT_EQUAL_MESSAGE(error, decoded.error, request);
	TEST_ASSERT_NOT_NULL_MESSAGE(ocre_ipc_get(&decoded, "message"), request);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(ocre_ipc_get(&decoded, "message"), reason),
				     ocre_ipc_get(&decoded, "message"));
}

static void assert_encoded(const char *expected, bool answer)
{
	free(data);
	data = NULL;
	TEST_ASSERT_EQUAL(OCRE_IPC_OK, ocre_ipc_encode(&message, answer, &data, &data_len));
	TEST_ASSERT_EQUAL_size_t(strlen(expected), data_len);
	TEST_ASSERT_EQUAL_MEMORY(expected, data, data_len);
}

/* Encoding. This is what is on the wire. If one of these tests fails, old clients do not work anymore. */

static void test_encode_request(void)
{
	message.request = OCRE_IPC_INFO;
	assert_encoded("ocre 1 info\n\n", false);

	message.request = OCRE_IPC_CREATE;
	ocre_ipc_add(&message, "id", "web");
	ocre_ipc_add(&message, "image", "server.wasm");
	ocre_ipc_add(&message, "runtime", NULL);
	ocre_ipc_add(&message, "arg", "");
	ocre_ipc_add(&message, "arg", "two words");
	ocre_ipc_add(&message, "env", "TEXT=first line\nsecond line");
	assert_encoded("ocre 1 create\nid=web\nimage=server.wasm\narg=\narg=two words\n"
		       "env=TEXT=first line\\nsecond line\n\n",
		       false);
}

static void test_encode_answer(void)
{
	assert_encoded("ocre 1 ok\n\n", true);

	ocre_ipc_add(&message, "exit_code", "3");
	assert_encoded("ocre 1 ok\nexit_code=3\n\n", true);

	message.error = OCRE_IPC_ERROR_NOT_FOUND;
	assert_encoded("ocre 1 error not_found\nexit_code=3\n\n", true);
}

static void test_encode_errors(void)
{
	static const char *const reasons[] = {
		[OCRE_IPC_ERROR_MALFORMED] = "malformed",
		[OCRE_IPC_ERROR_VERSION] = "version",
		[OCRE_IPC_ERROR_UNKNOWN_REQUEST] = "unknown_request",
		[OCRE_IPC_ERROR_UNKNOWN_FIELD] = "unknown_field",
		[OCRE_IPC_ERROR_TOO_LARGE] = "too_large",
		[OCRE_IPC_ERROR_BUSY] = "busy",
		[OCRE_IPC_ERROR_CLOSING] = "closing",
		[OCRE_IPC_ERROR_NOT_FOUND] = "not_found",
		[OCRE_IPC_ERROR_EXISTS] = "exists",
		[OCRE_IPC_ERROR_IN_USE] = "in_use",
		[OCRE_IPC_ERROR_NOT_RUNNING] = "not_running",
		[OCRE_IPC_ERROR_FAILED] = "failed",
	};

	for (int i = 1; i <= OCRE_IPC_ERROR_FAILED; i++) {
		char expected[64];

		snprintf(expected, sizeof(expected), "ocre 1 error %s\n\n", reasons[i]);
		message.error = i;
		assert_encoded(expected, true);
		TEST_ASSERT_EQUAL(OCRE_IPC_OK, decode_text(expected, true));
		TEST_ASSERT_EQUAL(i, decoded.error);
	}
}

/* Values */

static void test_every_byte_comes_back(void)
{
	/* All of them, and each one after each other one */

	for (int a = 1; a < 256; a++) {
		char value[2 * 255 + 1] = "";
		size_t len = 0;

		for (int b = 1; b < 256; b++) {
			value[len++] = (char)a;
			value[len++] = (char)b;
		}

		ocre_ipc_clear(&message);
		free(data);
		data = NULL;
		ocre_ipc_add(&message, "message", value);
		TEST_ASSERT_EQUAL(OCRE_IPC_OK, ocre_ipc_encode(&message, true, &data, &data_len));
		TEST_ASSERT_EQUAL_size_t(data_len, ocre_ipc_find_end(data, data_len));
		TEST_ASSERT_EQUAL(OCRE_IPC_OK, decode(data, data_len, true));
		TEST_ASSERT_EQUAL_INT(0, strcmp(value, ocre_ipc_get(&decoded, "message")));
	}
}

static void test_escapes(void)
{
	static const struct {
		const char *encoded;
		const char *value;
	} values[] = {
		{"\\n", "\n"},	  {"\\\\", "\\"},     {"\\\\n", "\\n"},	      {"\\\\\\n", "\\\n"},
		{"a=b=", "a=b="}, {"\\n\\n", "\n\n"}, {" a\r\t ", " a\r\t "}, {"\xc3\xa9", "\xc3\xa9"},
	};

	for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); i++) {
		char expected[64];

		ocre_ipc_clear(&message);
		ocre_ipc_add(&message, "x", values[i].value);
		snprintf(expected, sizeof(expected), "ocre 1 ok\nx=%s\n\n", values[i].encoded);
		assert_encoded(expected, true);
		TEST_ASSERT_EQUAL(OCRE_IPC_OK, decode_text(expected, true));
		TEST_ASSERT_EQUAL_STRING(values[i].value, ocre_ipc_get(&decoded, "x"));
	}

	/* Nothing else can follow a '\', also not the end of the line */

	assert_refused(OCRE_IPC_ERROR_MALFORMED, "'\\'", "ocre 1 kill\nid=a\\\n\n");
	assert_refused(OCRE_IPC_ERROR_MALFORMED, "'\\'", "ocre 1 kill\nid=a\\t\n\n");
	assert_refused(OCRE_IPC_ERROR_MALFORMED, "'\\'", "ocre 1 kill\nid=a\\\\\\\n\n");
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, decode_text("ocre 1 ok\nid=a\\\n\n", true));
}

/* Fields */

static void test_get_and_next(void)
{
	TEST_ASSERT_NULL(ocre_ipc_next(&message, NULL));
	TEST_ASSERT_NULL(ocre_ipc_get(&message, "id"));

	ocre_ipc_add(&message, "id2", "wrong");
	ocre_ipc_add(&message, "id", "a=b");
	ocre_ipc_add(&message, "i", "wrong");
	ocre_ipc_add(&message, "id", "second");

	const char *field = ocre_ipc_next(&message, NULL);

	TEST_ASSERT_EQUAL_STRING("id2=wrong", field);
	TEST_ASSERT_NULL(ocre_ipc_value(field, "id"));
	field = ocre_ipc_next(&message, field);
	TEST_ASSERT_EQUAL_STRING("a=b", ocre_ipc_value(field, "id"));
	field = ocre_ipc_next(&message, field);
	field = ocre_ipc_next(&message, field);
	TEST_ASSERT_EQUAL_STRING("id=second", field);
	TEST_ASSERT_NULL(ocre_ipc_next(&message, field));

	TEST_ASSERT_EQUAL_STRING("a=b", ocre_ipc_get(&message, "id"));
	TEST_ASSERT_NULL(ocre_ipc_get(&message, "id3"));

	ocre_ipc_clear(&message);
	TEST_ASSERT_NULL(ocre_ipc_next(&message, NULL));
	TEST_ASSERT_EQUAL_size_t(0, message.size);
}

/* The rules of the requests */

static void test_requests(void)
{
	for (int i = OCRE_IPC_NONE + 1; i < OCRE_IPC_REQUEST_COUNT; i++) {
		const struct ocre_ipc_info *info = ocre_ipc_get_info(i);

		/* Without the fields that it needs, one after the other */

		for (int missing = 0; missing < info->required; missing++) {
			ocre_ipc_clear(&message);
			message.request = i;

			for (int j = 0; j < info->required; j++) {
				ocre_ipc_add(&message, info->fields[j], j == missing ? NULL : "x");
			}

			free(data);
			TEST_ASSERT_EQUAL(OCRE_IPC_OK, ocre_ipc_encode(&message, false, &data, &data_len));
			TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, decode(data, data_len, false));
			TEST_ASSERT_NOT_NULL(strstr(ocre_ipc_get(&decoded, "message"), info->fields[missing]));
		}

		/* With all the fields */

		ocre_ipc_clear(&message);
		message.request = i;

		for (int j = 0; info->fields[j]; j++) {
			char name[32];
			const size_t len = strcspn(info->fields[j], "=*");

			snprintf(name, sizeof(name), "%.*s", (int)len, info->fields[j]);
			ocre_ipc_add(&message, name, info->fields[j][len] == '=' ? info->fields[j] + len + 1 : "x");

			if (info->fields[j][len] == '*') {
				ocre_ipc_add(&message, name, "y");
			}
		}

		free(data);
		TEST_ASSERT_EQUAL(OCRE_IPC_OK, ocre_ipc_encode(&message, false, &data, &data_len));
		TEST_ASSERT_EQUAL_MESSAGE(OCRE_IPC_OK, decode(data, data_len, false), info->name);
		TEST_ASSERT_EQUAL(i, decoded.request);
		TEST_ASSERT_EQUAL_size_t(message.size, decoded.size);
		TEST_ASSERT_TRUE(!message.size || !memcmp(message.fields, decoded.fields, message.size));
	}
}

static void test_refused_fields(void)
{
	assert_refused(OCRE_IPC_ERROR_UNKNOWN_FIELD, "'read_only'", "ocre 1 create\nimage=a\nread_only=1\n\n");
	assert_refused(OCRE_IPC_ERROR_UNKNOWN_FIELD, "'id'", "ocre 1 info\nid=a\n\n");
	assert_refused(OCRE_IPC_ERROR_UNKNOWN_FIELD, "''", "ocre 1 info\n=a\n\n");
	assert_refused(OCRE_IPC_ERROR_UNKNOWN_FIELD, "'i'", "ocre 1 kill\nid=a\ni=a\n\n");
	assert_refused(OCRE_IPC_ERROR_UNKNOWN_FIELD, "'id2'", "ocre 1 kill\nid=a\nid2=a\n\n");
	assert_refused(OCRE_IPC_ERROR_UNKNOWN_FIELD, "'arg*'", "ocre 1 create\nimage=a\narg*=a\n\n");
	assert_refused(OCRE_IPC_ERROR_MALFORMED, "'id'", "ocre 1 kill\nid=a\nid=b\n\n");
	assert_refused(OCRE_IPC_ERROR_MALFORMED, "'follow'", "ocre 1 logs\nid=a\nfollow=yes\n\n");
	assert_refused(OCRE_IPC_ERROR_MALFORMED, "'follow'", "ocre 1 logs\nid=a\nfollow=0\n\n");
	assert_refused(OCRE_IPC_ERROR_MALFORMED, "'follow'", "ocre 1 logs\nid=a\nfollow=11\n\n");
	assert_refused(OCRE_IPC_ERROR_MALFORMED, "'='", "ocre 1 kill\nid\n\n");
}

static void test_refused_requests(void)
{
	assert_refused(OCRE_IPC_ERROR_UNKNOWN_REQUEST, "'restart'", "ocre 1 restart\nid=a\n\n");
	assert_refused(OCRE_IPC_ERROR_UNKNOWN_REQUEST, "'none'", "ocre 1 none\n\n");
	assert_refused(OCRE_IPC_ERROR_UNKNOWN_REQUEST, "''", "ocre 1 \n\n");
	assert_refused(OCRE_IPC_ERROR_UNKNOWN_REQUEST, "'info '", "ocre 1 info \n\n");
	assert_refused(OCRE_IPC_ERROR_UNKNOWN_REQUEST, "'ok'", "ocre 1 ok\n\n");
}

static void test_not_a_message(void)
{
	static const char *const texts[] = {
		"\n",
		"\n\n",
		"GET / HTTP/1.1\n\n",
		"ocre\n\n",
		"ocre \n\n",
		"ocre info\n\n",
		"ocre 1\n\n",
		"ocre 1info\n\n",
		"ocre -1 info\n\n",
		"ocre +1 info\n\n",
		"ocre  1 info\n\n",
		" ocre 1 info\n\n",
		"Ocre 1 info\n\n",
		"id=a\n\n",
	};

	for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
		assert_refused(OCRE_IPC_ERROR_MALFORMED, "not a message", texts[i]);
		TEST_ASSERT_EQUAL_MESSAGE(OCRE_IPC_ERROR_MALFORMED, decode_text(texts[i], true), texts[i]);
	}

	/* Not complete, or with something after it */

	assert_refused(OCRE_IPC_ERROR_MALFORMED, "after it", "ocre 1 info\n");
	assert_refused(OCRE_IPC_ERROR_MALFORMED, "after it", "ocre 1 info\n\nx");
	assert_refused(OCRE_IPC_ERROR_MALFORMED, "after it", "ocre 1 info\n\n\n");

	/* A zero byte */

	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, decode("ocre 1 kill\nid=a\0b\n\n", 20, false));
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, decode("ocre 1 kill\nid=a\n\0\n", 19, false));
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, decode("ocre 1 info\0\n\n", 14, false));
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, decode("ocre 1 ok\nid=\0\n\n", 16, true));

	/* The first line never ends */

	char line[1000];

	memset(line, 'a', sizeof(line));
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, decode(line, sizeof(line), false));
	memcpy(line, "ocre 1 ", 7);
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, decode(line, sizeof(line), false));
}

static void test_versions(void)
{
	/* In both directions, the text has both versions. The rest of the message can be anything. */

	assert_refused(OCRE_IPC_ERROR_VERSION,
		       "ocred speaks version 1 of the protocol, and the client speaks version 2",
		       "ocre 2 something new\n\n");
	assert_refused(OCRE_IPC_ERROR_VERSION, "version 0", "ocre 0 info\n\n");
	assert_refused(OCRE_IPC_ERROR_VERSION, "version 12345", "ocre 12345 info\nno field\n\n");
	assert_refused(OCRE_IPC_ERROR_VERSION, "version", "ocre 99999999999999999999999999 info\n\n");

	/* This is what the client gets */

	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_VERSION, decode_text("ocre 2 info\n\n", false));
	TEST_ASSERT_EQUAL(OCRE_IPC_OK, ocre_ipc_encode(&decoded, true, &data, &data_len));
	TEST_ASSERT_EQUAL_INT(0, strncmp(data, "ocre 1 error version\nmessage=", 29));

	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_VERSION, decode_text("ocre 2 error version\n\n", true));
	TEST_ASSERT_EQUAL_STRING("ocred speaks version 2 of the protocol, and the client speaks version 1",
				 ocre_ipc_get(&decoded, "message"));
}

static void test_answers(void)
{
	/* We do not know this field and this reason, because the daemon is newer */

	TEST_ASSERT_EQUAL(OCRE_IPC_OK, decode_text("ocre 1 ok\nnew=1\nid=a\nid=b\n\n", true));
	TEST_ASSERT_EQUAL(OCRE_IPC_OK, decoded.error);
	TEST_ASSERT_EQUAL_STRING("a", ocre_ipc_get(&decoded, "id"));

	TEST_ASSERT_EQUAL(OCRE_IPC_OK, decode_text("ocre 1 error something_new\nmessage=text\n\n", true));
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_FAILED, decoded.error);
	TEST_ASSERT_EQUAL_STRING("text", ocre_ipc_get(&decoded, "message"));

	/* These are not answers */

	static const char *const texts[] = {"ocre 1 info\n\n", "ocre 1 error\n\n", "ocre 1 okay\n\n", "ocre 1 \n\n"};

	for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
		TEST_ASSERT_EQUAL_MESSAGE(OCRE_IPC_ERROR_MALFORMED, decode_text(texts[i], true), texts[i]);
	}
}

/* Receiving and limits */

static void test_find_end(void)
{
	static const char text[] = "ocre 1 kill\nid=a\\n\\nb\n\n";
	const size_t len = sizeof(text) - 1;

	/* One byte at a time */

	for (size_t i = 0; i < len; i++) {
		TEST_ASSERT_EQUAL_size_t(0, ocre_ipc_find_end(text, i));
	}

	TEST_ASSERT_EQUAL_size_t(len, ocre_ipc_find_end(text, len));

	/* It does not look at what comes after it */

	TEST_ASSERT_EQUAL_size_t(4, ocre_ipc_find_end("ab\n\ncd\n\n", 8));
	TEST_ASSERT_EQUAL_size_t(1, ocre_ipc_find_end("\n", 1));
	TEST_ASSERT_EQUAL_size_t(0, ocre_ipc_find_end("a\n", 2));
}

static void test_size_limit(void)
{
	/* "ocre 1 kill\nid=" and "\n\n" */

	const size_t largest = OCRE_IPC_REQUEST_MAX - 15 - 2;
	char *value = malloc(largest + 2);

	TEST_ASSERT_NOT_NULL(value);
	memset(value, 'a', largest + 1);
	value[largest + 1] = '\0';

	/* One byte too much. An answer has no limit. */

	message.request = OCRE_IPC_KILL;
	ocre_ipc_add(&message, "id", value);
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_TOO_LARGE, ocre_ipc_encode(&message, false, &data, &data_len));
	TEST_ASSERT_EQUAL(OCRE_IPC_OK, ocre_ipc_encode(&message, true, &data, &data_len));
	TEST_ASSERT_EQUAL(OCRE_IPC_OK, decode(data, data_len, true));
	TEST_ASSERT_EQUAL_STRING(value, ocre_ipc_get(&decoded, "id"));

	/* Somebody else can still send it */

	char *request = malloc(OCRE_IPC_REQUEST_MAX + 2);

	TEST_ASSERT_NOT_NULL(request);
	snprintf(request, OCRE_IPC_REQUEST_MAX + 2, "ocre 1 kill\nid=%s\n\n", value);
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_TOO_LARGE, decode(request, OCRE_IPC_REQUEST_MAX + 1, false));
	free(request);

	/* The largest one */

	value[largest] = '\0';
	ocre_ipc_clear(&message);
	message.request = OCRE_IPC_KILL;
	ocre_ipc_add(&message, "id", value);
	free(data);
	data = NULL;
	TEST_ASSERT_EQUAL(OCRE_IPC_OK, ocre_ipc_encode(&message, false, &data, &data_len));
	TEST_ASSERT_EQUAL_size_t(OCRE_IPC_REQUEST_MAX, data_len);
	TEST_ASSERT_EQUAL(OCRE_IPC_OK, decode(data, data_len, false));
	TEST_ASSERT_EQUAL_STRING(value, ocre_ipc_get(&decoded, "id"));

	free(value);
}

static void test_without_memory(void)
{
	static const char request[] = "ocre 1 kill\nid=a\n\n";

	/* A field that is lost must not be sent as if it was never there */

	message.request = OCRE_IPC_KILL;
	fail_alloc_start(1);
	ocre_ipc_add(&message, "id", "a");
	TEST_ASSERT_TRUE(fail_alloc_stop());
	TEST_ASSERT_TRUE(message.failed);
	ocre_ipc_add(&message, "id", "a");
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_FAILED, ocre_ipc_encode(&message, false, &data, &data_len));
	assert_encoded("ocre 1 error failed\n\n", true);
	free(data);
	data = NULL;

	ocre_ipc_clear(&message);
	message.request = OCRE_IPC_KILL;
	ocre_ipc_add(&message, "id", "a");
	fail_alloc_start(1);
	enum ocre_ipc_error error = ocre_ipc_encode(&message, false, &data, &data_len);
	TEST_ASSERT_TRUE(fail_alloc_stop());
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_FAILED, error);

	fail_alloc_start(1);
	error = ocre_ipc_decode(request, sizeof(request) - 1, false, &decoded);
	TEST_ASSERT_TRUE(fail_alloc_stop());
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_FAILED, error);
	ocre_ipc_clear(&decoded);

	/* Not even for the reason */

	fail_alloc_start(1);
	error = ocre_ipc_decode("x\n\n", 3, false, &decoded);
	TEST_ASSERT_TRUE(fail_alloc_stop());
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, error);
	TEST_ASSERT_NULL(ocre_ipc_get(&decoded, "message"));
}

/* Whatever we receive, we must not crash, leak, or read out of bounds. The sanitizers do the actual checks. */
static void test_corrupted(void)
{
	char text[] = "ocre 1 create\nid=id\nimage=a.wasm\ndetached=1\narg=a\\nb\\\\\nenv=A=B\n\n";
	const size_t len = sizeof(text) - 1;

	TEST_ASSERT_EQUAL(OCRE_IPC_OK, decode(text, len, false));

	/* Truncated */

	for (size_t i = 0; i < len; i++) {
		TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, decode(text, i, false));
	}

	/* Every possible value on every position. What is accepted must come back in the same way. */

	for (size_t i = 0; i < len; i++) {
		const char original = text[i];

		for (int value = 0; value <= UINT8_MAX; value++) {
			text[i] = (char)value;
			decode(text, len, true);

			if (!decode(text, len, false)) {
				free(data);
				TEST_ASSERT_EQUAL(OCRE_IPC_OK, ocre_ipc_encode(&decoded, false, &data, &data_len));
				TEST_ASSERT_EQUAL_size_t(len, data_len);
				TEST_ASSERT_EQUAL_MEMORY(text, data, len);
			}
		}

		text[i] = original;
	}
}

static void test_random_messages(void)
{
	/* More often the bytes that mean something */

	static const char bytes[] = "\n\n\n===\\\\\\nnid1 \0ax";

	srand(1);

	for (int i = 0; i < 20000; i++) {
		char text[64] = "ocre 1 kill\nid=";
		const size_t start = rand() % 2 ? 15 : 12;
		const size_t len = start + rand() % (sizeof(text) - start);

		for (size_t j = start; j < len; j++) {
			text[j] = bytes[rand() % (sizeof(bytes) - 1)];
		}

		if (len && !decode(text, len, false)) {
			free(data);
			TEST_ASSERT_EQUAL(OCRE_IPC_OK, ocre_ipc_encode(&decoded, false, &data, &data_len));
			TEST_ASSERT_EQUAL_size_t(len, data_len);
			TEST_ASSERT_EQUAL_MEMORY(text, data, len);
		}
	}
}

/* The page and the code have to say the same */

static const char *read_page(void)
{
	if (!page) {
		page = read_repository_file("docs/how-it-works/ControlProtocol.md", NULL);
	}

	return page;
}

/* Get a cell of the row of a table that has `NAME` in its first cell. The rows are searched from the title on. */
static void get_cell(const char *title, const char *name, int number, char *cell, size_t size)
{
	char quoted[64];
	const char *line = strstr(read_page(), title);

	TEST_ASSERT_NOT_NULL_MESSAGE(line, title);
	snprintf(quoted, sizeof(quoted), "`%s`", name);

	while ((line = strstr(line, "\n| "))) {
		line += 2;

		const char *found = strstr(line, quoted);

		if (found && found < line + strcspn(line, "|\n")) {
			for (int i = 0; i < number; i++) {
				line += strcspn(line, "|") + 1;
			}

			snprintf(cell, size, "%.*s", (int)strcspn(line, "|\n"), line);
			return;
		}
	}

	TEST_FAIL_MESSAGE(name);
}

static int count_names(const char *cell)
{
	int count = 0;

	for (; *cell; cell++) {
		count += *cell == '`';
	}

	return count / 2;
}

/* Count the names in the first cells of the first table after this title */
static int count_rows(const char *title)
{
	int count = 0;
	const char *line = strstr(read_page(), title);

	TEST_ASSERT_NOT_NULL_MESSAGE(line, title);
	line = strstr(line, "\n| ");
	TEST_ASSERT_NOT_NULL_MESSAGE(line, title);

	for (line++; *line == '|'; line += strcspn(line, "\n") + 1) {
		char cell[256];

		snprintf(cell, sizeof(cell), "%.*s", (int)strcspn(line + 1, "|"), line + 1);
		count += count_names(cell);
	}

	return count;
}

static void test_table_of_the_page(void)
{
	/* Also nothing that the code does not have */

	TEST_ASSERT_EQUAL_INT(OCRE_IPC_REQUEST_COUNT - 1, count_rows("\n## Requests\n"));

	for (int i = OCRE_IPC_NONE + 1; i < OCRE_IPC_REQUEST_COUNT; i++) {
		char cell[256];
		int count = 0;
		const struct ocre_ipc_info *info = ocre_ipc_get_info(i);

		get_cell("\n## Requests\n", info->name, 2, cell, sizeof(cell));
		TEST_ASSERT_EQUAL_MESSAGE(info->files, strstr(cell, "yes") != NULL, info->name);

		get_cell("\n## Requests\n", info->name, 1, cell, sizeof(cell));

		const bool has_section = strstr(cell, "below");

		for (; info->fields[count]; count++) {
			char name[32];
			char quoted[40];

			snprintf(name, sizeof(name), "%.*s", (int)strcspn(info->fields[count], "=*"),
				 info->fields[count]);

			if (has_section) {
				char meaning[256];

				get_cell("\n### create\n", name, 1, meaning, sizeof(meaning));
				TEST_ASSERT_EQUAL_MESSAGE(strchr(info->fields[count], '=') != NULL,
							  strstr(meaning, "`1`") != NULL, name);
				TEST_ASSERT_EQUAL_MESSAGE(strchr(info->fields[count], '*') != NULL,
							  strstr(meaning, "A list") != NULL, name);
			} else {
				snprintf(quoted, sizeof(quoted), "`%s`", name);
				TEST_ASSERT_NOT_NULL_MESSAGE(strstr(cell, quoted), quoted);
			}
		}

		if (has_section) {
			TEST_ASSERT_EQUAL_INT(count, count_rows("\n### create\n"));
		} else {
			TEST_ASSERT_EQUAL_INT_MESSAGE(count_names(cell), count, info->name);
			TEST_ASSERT_EQUAL_MESSAGE(info->required == 0 && count > 0,
						  strstr(cell, "only this one") || strstr(cell, "optional"),
						  info->name);
		}
	}
}

static void test_reasons_of_the_page(void)
{
	TEST_ASSERT_EQUAL_INT(OCRE_IPC_ERROR_FAILED, count_rows("\n## Errors\n"));

	for (int i = 1; i <= OCRE_IPC_ERROR_FAILED; i++) {
		char cell[256];
		char reason[32];

		message.error = i;
		free(data);
		TEST_ASSERT_EQUAL(OCRE_IPC_OK, ocre_ipc_encode(&message, true, &data, &data_len));
		TEST_ASSERT_EQUAL_INT(1, sscanf(data, "ocre 1 error %31s", reason));
		get_cell("\n## Errors\n", reason, 1, cell, sizeof(cell));
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_encode_request);
	RUN_TEST(test_encode_answer);
	RUN_TEST(test_encode_errors);
	RUN_TEST(test_every_byte_comes_back);
	RUN_TEST(test_escapes);
	RUN_TEST(test_get_and_next);
	RUN_TEST(test_requests);
	RUN_TEST(test_refused_fields);
	RUN_TEST(test_refused_requests);
	RUN_TEST(test_not_a_message);
	RUN_TEST(test_versions);
	RUN_TEST(test_answers);
	RUN_TEST(test_find_end);
	RUN_TEST(test_size_limit);
	RUN_TEST(test_without_memory);
	RUN_TEST(test_corrupted);
	RUN_TEST(test_random_messages);
	RUN_TEST(test_table_of_the_page);
	RUN_TEST(test_reasons_of_the_page);
	return UNITY_END();
}
