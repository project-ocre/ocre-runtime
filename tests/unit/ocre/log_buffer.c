/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The log of a container in memory, which is used on Zephyr and NuttX */

#include <string.h>

#include <unity.h>

#include "log_buffer.h"

#define SIZE 300

static struct ocre_log_buffer *log_buffer;
static struct ocre_log_position position;

void setUp(void)
{
	log_buffer = ocre_log_buffer_create(SIZE);
	TEST_ASSERT_NOT_NULL(log_buffer);
	position = (struct ocre_log_position){0};
}

void tearDown(void)
{
	ocre_log_buffer_destroy(log_buffer);
}

static void write_text(int stream, const char *text)
{
	ocre_log_buffer_write(log_buffer, stream, text, strlen(text));
}

static void assert_read(int expected_stream, const char *expected)
{
	int stream = 0;
	char data[SIZE + 1];

	size_t len = ocre_log_buffer_read(log_buffer, &position, &stream, data, SIZE);
	data[len] = '\0';

	TEST_ASSERT_EQUAL_STRING(expected, data);

	if (len) {
		TEST_ASSERT_EQUAL_INT(expected_stream, stream);
	}
}

static void test_empty(void)
{
	assert_read(0, "");
	write_text(1, "");
	assert_read(0, "");
}

static void test_streams(void)
{
	write_text(1, "a");
	write_text(1, "b");
	write_text(2, "c");
	write_text(1, "d");

	assert_read(1, "ab");
	assert_read(2, "c");
	assert_read(1, "d");
	assert_read(0, "");

	/* What is written later to the same stream */

	write_text(1, "e");
	assert_read(1, "e");
	write_text(2, "f");
	assert_read(2, "f");
	assert_read(0, "");
}

static void test_read_in_pieces(void)
{
	int stream;
	char c;

	write_text(1, "ab");
	write_text(2, "c");

	for (const char *expected = "abc"; *expected; expected++) {
		TEST_ASSERT_EQUAL_size_t(1, ocre_log_buffer_read(log_buffer, &position, &stream, &c, 1));
		TEST_ASSERT_EQUAL_CHAR(*expected, c);
		TEST_ASSERT_EQUAL_INT(*expected == 'c' ? 2 : 1, stream);
	}

	TEST_ASSERT_EQUAL_size_t(0, ocre_log_buffer_read(log_buffer, &position, &stream, &c, 1));
}

/* Read everything. Returns the length. */
static size_t read_all(struct ocre_log_position *from, char *data)
{
	int stream;
	size_t len;
	size_t total = 0;

	while ((len = ocre_log_buffer_read(log_buffer, from, &stream, data + total, 7))) {
		total += len;
		TEST_ASSERT_LESS_OR_EQUAL_size_t(SIZE, total);
	}

	return total;
}

static void test_keeps_the_end(void)
{
	char data[SIZE + 7];
	struct ocre_log_position slow = {0};
	unsigned int written = 0;

	/* All the lengths, so that the records are at all the places of the buffer */

	for (int round = 0; round < 20; round++) {
		for (size_t len = 1; len <= SIZE; len++) {
			char text[SIZE];

			for (size_t i = 0; i < len; i++) {
				text[i] = (char)(written++ % 251);
			}

			ocre_log_buffer_write(log_buffer, 1 + len % 2, text, len);

			/* Who reads all the time gets everything that fits. Who does not, gets the end. */

			struct ocre_log_position new = {0};
			struct ocre_log_position *readers[] = {&position, &new, len % 50 ? NULL : &slow};

			for (size_t r = 0; r < 3; r++) {
				size_t count = readers[r] ? read_all(readers[r], data) : 0;

				for (size_t i = 0; i < count; i++) {
					TEST_ASSERT_EQUAL_CHAR((char)((written - count + i) % 251), data[i]);
				}

				if (r == 0 && len < SIZE - 260) {
					TEST_ASSERT_EQUAL_size_t(len, count);
				}

				if (r == 1 && (round || len > 30)) {
					TEST_ASSERT_GREATER_THAN_size_t(30, count);
				}
			}
		}
	}
}

static void test_reset(void)
{
	struct ocre_log_position new = {0};

	write_text(1, "old");
	assert_read(1, "old");
	ocre_log_buffer_reset(log_buffer);
	assert_read(0, "");
	write_text(1, "new");
	assert_read(1, "new");

	position = new;
	assert_read(1, "new");
}

static void test_get_end(void)
{
	/* Only what is written later, also if it is added to the last record */

	position = ocre_log_buffer_get_end(log_buffer);
	assert_read(0, "");
	write_text(1, "a");
	assert_read(1, "a");

	write_text(1, "old");
	position = ocre_log_buffer_get_end(log_buffer);
	assert_read(0, "");
	write_text(1, "new");
	assert_read(1, "new");
	write_text(2, "x");
	assert_read(2, "x");
}

static void test_small(void)
{
	/* It is never too small to work */

	ocre_log_buffer_destroy(log_buffer);
	log_buffer = ocre_log_buffer_create(1);
	TEST_ASSERT_NOT_NULL(log_buffer);

	write_text(1, "text");
	assert_read(1, "text");
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_empty);
	RUN_TEST(test_streams);
	RUN_TEST(test_read_in_pieces);
	RUN_TEST(test_keeps_the_end);
	RUN_TEST(test_reset);
	RUN_TEST(test_get_end);
	RUN_TEST(test_small);
	return UNITY_END();
}
