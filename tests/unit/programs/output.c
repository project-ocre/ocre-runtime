/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The log of a container on Linux. Each file has 16 KB here. The system tests have the rest. */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>

#include <unity.h>

#include "../../../src/programs/common/output.h"

#include "capture.h"
#include "files.h"
#include "worker.h"

#define LINE_LEN 64

static struct ocre_output *output;
static int ends[2];

/* How many of the next calls fail, or only write a part */
static int fail_writev, partial_writev, fail_rename;

/* The same for pread(), and what the container writes just before the next one. Another thread can follow the log
 * at the same time.
 */
static atomic_bool fail_pread;
struct late {
	const char *data;
	size_t len;
};
static _Atomic(const struct late *) late;

ssize_t __real_writev(int fd, const struct iovec *iov, int count);
ssize_t __wrap_writev(int fd, const struct iovec *iov, int count);
int __real_rename(const char *old_path, const char *new_path);
int __wrap_rename(const char *old_path, const char *new_path);
ssize_t __real_pread(int fd, void *data, size_t size, off_t offset);
ssize_t __wrap_pread(int fd, void *data, size_t size, off_t offset);

static void tmp_append(const char *name, const void *data, size_t size)
{
	const int fd = open(tmp_path(name), O_WRONLY | O_APPEND | O_CLOEXEC);

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL_INT(size, write(fd, data, size));
	close(fd);
}

ssize_t __wrap_pread(int fd, void *data, size_t size, off_t offset)
{
	const struct late *more = atomic_exchange(&late, NULL);

	if (more) {
		tmp_append("log", more->data, more->len);
	}

	if (atomic_exchange(&fail_pread, false)) {
		errno = EIO;
		return -1;
	}

	return __real_pread(fd, data, size, offset);
}

ssize_t __wrap_writev(int fd, const struct iovec *iov, int count)
{
	if (fail_writev) {
		fail_writev--;
		errno = ENOSPC;
		return -1;
	}

	if (partial_writev) {
		partial_writev--;
		return write(fd, iov[0].iov_base, 5);
	}

	return __real_writev(fd, iov, count);
}

int __wrap_rename(const char *old_path, const char *new_path)
{
	if (fail_rename) {
		fail_rename--;
		errno = ENOSPC;
		return -1;
	}

	return __real_rename(old_path, new_path);
}

static void open_output(void)
{
	output = ocre_output_open(tmp_dir);
	TEST_ASSERT_NOT_NULL(output);
	TEST_ASSERT_EQUAL_INT(0, ocre_output_start(output, (int[]){OCRE_OUTPUT_LOG_ONLY, OCRE_OUTPUT_LOG_ONLY}, ends));
}

static void close_output(void)
{
	if (output) {
		close(ends[0]);
		close(ends[1]);
		ocre_output_process(output);
		ocre_output_close(output);
		output = NULL;
	}
}

void setUp(void)
{
	fail_writev = partial_writev = fail_rename = 0;
	fail_pread = false;
	late = NULL;
	tmp_dir_create();
	open_output();
}

void tearDown(void)
{
	capture_stop();
	close_output();

	if (!access(tmp_dir, F_OK)) {
		tmp_dir_remove();
	}
}

/* The container writes this, and the supervisor copies it */
static void print(const char *text)
{
	TEST_ASSERT_EQUAL_INT(strlen(text), write(ends[0], text, strlen(text)));
	ocre_output_process(output);
}

/* Lines with the numbers from first to last. The log has them in records of one line. */
static void print_lines(int first, int last)
{
	char line[LINE_LEN + 1];

	for (int i = first; i <= last; i++) {
		snprintf(line, sizeof(line), "%0*d\n", LINE_LEN - 1, i);
		print(line);
	}
}

/* Runs ocre_output_print() in a thread. Nobody reads its output yet, and it only has space for one page. */
struct reading {
	struct worker worker;
	bool follow;
	int fds[2];
	char text[64 * 1024];
	size_t len;
};

static struct reading reading;

static int print_log(void *arg)
{
	const struct reading *this = arg;
	const int rc = ocre_output_print(tmp_dir, this->follow, this->fds[1], this->fds[1]);

	close(this->fds[1]);

	return rc;
}

static void start_reading(bool follow)
{
	reading = (struct reading){.follow = follow};
	TEST_ASSERT_EQUAL_INT(0, pipe2(reading.fds, O_CLOEXEC));
	TEST_ASSERT_GREATER_THAN_INT(0, fcntl(reading.fds[1], F_SETPIPE_SZ, 4096));
	worker_start(&reading.worker, print_log, &reading);
}

static int finish_reading(void)
{
	ssize_t len;

	while ((len = read(reading.fds[0], reading.text + reading.len, sizeof(reading.text) - reading.len - 1)) > 0) {
		reading.len += len;
	}

	reading.text[reading.len] = '\0';
	close(reading.fds[0]);

	return worker_join(&reading.worker);
}

/* The lines have to be there without a gap */
static void check_lines(const char *text, int first, int last)
{
	char line[LINE_LEN + 1];

	for (int i = first; i <= last; i++) {
		snprintf(line, sizeof(line), "%0*d\n", LINE_LEN - 1, i);
		TEST_ASSERT_EQUAL_STRING_LEN(line, text, LINE_LEN);
		text += LINE_LEN;
	}

	TEST_ASSERT_EQUAL_STRING("", text);
}

static void check_log(const char *expected)
{
	start_reading(false);
	TEST_ASSERT_EQUAL_INT(0, finish_reading());
	TEST_ASSERT_EQUAL_STRING(expected, reading.text);
}

static void test_log(void)
{
	print("one\n");
	print("two\n");
	check_log("one\ntwo\n");

	/* The end is not a part of the output, and there can be more after it */

	ocre_output_end(output);
	check_log("one\ntwo\n");
	close_output();
	open_output();
	print("three\n");
	check_log("one\ntwo\nthree\n");

	ocre_output_reset(output);
	check_log("");
}

static void test_rotation(void)
{
	/* 227 lines fit in a file */

	print_lines(1, 600);
	start_reading(false);
	TEST_ASSERT_EQUAL_INT(0, finish_reading());
	check_lines(reading.text, 228, 600);
}

/* It writes faster than somebody reads. Then it has to end nevertheless. */
static void test_print_until_now(void)
{
	print_lines(1, 300);
	start_reading(false);
	TEST_ASSERT_TRUE(worker_wait_blocked(&reading.worker));
	print_lines(301, 900);
	TEST_ASSERT_EQUAL_INT(0, finish_reading());
	check_lines(reading.text, 1, 300);
}

static const char missing[] = "Some output of the container is missing here: the log could not be written\n";

/* For example, if the disk is full for a moment */
static void test_failed_write(void)
{
	char expected[256];

	print("one\n");
	fail_writev = 1;
	print("two\n");
	fail_writev = 2;
	print("three\n");
	print("four\n");
	partial_writev = 1;
	print("five\n");
	print("six\n");
	print("seven\n");

	snprintf(expected, sizeof(expected), "one\n%ssix\nseven\n", missing);
	check_log(expected);

	/* Also if it was the last output */

	fail_writev = 1;
	print("eight\n");
	ocre_output_end(output);
	snprintf(expected, sizeof(expected), "one\n%ssix\nseven\n%s", missing, missing);
	check_log(expected);

	/* But it does not concern the next log */

	fail_writev = 1;
	print("nine\n");
	ocre_output_reset(output);
	print("ten\n");
	check_log("ten\n");
}

/* The log is still good, so nothing must be removed from it */
static void test_failed_read(void)
{
	char expected[256];

	print("one\n");
	print("two\n");
	close_output();
	fail_pread = true;
	capture_start();
	open_output();
	capture_stop();
	TEST_ASSERT_EQUAL_STRING("Failed to open the log of the container: Input/output error\n", captured_stderr);
	print("three\n");
	snprintf(expected, sizeof(expected), "one\ntwo\n%sthree\n", missing);
	check_log(expected);
}

/* Only what was there at the beginning */
static void test_record_that_is_not_complete(void)
{
	static const char record[] = {1, 0, 0, 0, 5, 0, 0, 0, 'l', 'a', 't', 'e', '\n'};
	static const size_t header_len = 8;

	/* The first time, a part of the header is missing, and then only the data */

	for (size_t len = 5; len <= header_len; len += 3) {
		const struct late rest = {.data = record + len, .len = sizeof(record) - len};

		print("one\n");
		tmp_append("log", record, len);
		late = &rest;
		check_log("one\n");
		TEST_ASSERT_NULL(late);
		check_log("one\nlate\n");

		tearDown();
		setUp();
	}
}

static void test_failed_rotation(void)
{
	print_lines(1, 227);
	fail_rename = 2;
	print_lines(228, 230);

	start_reading(false);
	TEST_ASSERT_EQUAL_INT(0, finish_reading());

	const char *rest = reading.text + 227 * LINE_LEN;

	TEST_ASSERT_EQUAL_STRING_LEN(missing, rest, strlen(missing));
	check_lines(rest + strlen(missing), 230, 230);
}

/* The file cannot be opened again */
static void test_failed_open(void)
{
	char expected[256];

	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("log")));
	tmp_mkdir("log");
	capture_start();
	ocre_output_reset(output);
	print("one\n");
	print("two\n");
	capture_stop();
	TEST_ASSERT_EQUAL_STRING("Failed to open the log of the container: Is a directory\n", captured_stderr);

	TEST_ASSERT_EQUAL_INT(0, rmdir(tmp_path("log")));
	print("three\n");
	snprintf(expected, sizeof(expected), "%sthree\n", missing);
	check_log(expected);
}

/* What a loss of power can leave at the end of the file */
static void test_damaged_end(void)
{
	static const uint8_t ends_of_file[][20] = {
		{1, 0, 0},			   /* A part of the header */
		{1, 0, 0, 0, 9, 0, 0, 0, 'a'},	   /* A part of the data */
		{0},				   /* Zeros */
		{9, 0, 0, 0, 1, 0, 0, 0, 'a'},	   /* Another stream */
		{1, 0, 0, 0, 0xff, 0xff, 0xff, 1}, /* Too long */
	};
	static const size_t lens[] = {3, 9, 20, 9, 8};

	for (size_t i = 0; i < sizeof(lens) / sizeof(lens[0]); i++) {
		ocre_output_reset(output);
		print("one\n");
		close_output();

		const int fd = open(tmp_path("log"), O_WRONLY | O_APPEND);

		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
		TEST_ASSERT_EQUAL_INT(lens[i], write(fd, ends_of_file[i], lens[i]));
		close(fd);

		/* Before the container starts again, everything that is complete can be read */

		capture_start();
		check_log("one\n");
		capture_stop();
		TEST_ASSERT_EQUAL_STRING(i < 2 ? "" : "A part of the container log is damaged\n", captured_stderr);

		open_output();
		print("two\n");
		check_log("one\ntwo\n");
	}
}

/* The damage is in the older file */
static void test_damaged_old_file(void)
{
	print("one\n");
	close_output();
	TEST_ASSERT_EQUAL_INT(0, __real_rename(tmp_path("log"), tmp_path("log.old")));

	const int fd = open(tmp_path("log.old"), O_WRONLY | O_APPEND);

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL_INT(8, write(fd, "\0\0\0\0\0\0\0\0", 8));
	close(fd);
	open_output();
	print("two\n");
	capture_start();
	check_log("one\ntwo\n");
	start_reading(true);
	TEST_ASSERT_EQUAL_INT(0, finish_reading());
	capture_stop();
	TEST_ASSERT_EQUAL_STRING("one\ntwo\n", reading.text);
}

/* The supervisor holds this lock */
static int lock_config(void)
{
	tmp_write("config", "", 0);

	const int fd = open(tmp_path("config"), O_RDONLY | O_CLOEXEC);

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL_INT(0, flock(fd, LOCK_EX | LOCK_NB));

	return fd;
}

static void remove_files(void)
{
	tmp_dir_remove();
	TEST_ASSERT_TRUE(access(tmp_dir, F_OK));
}

/* Wait until the reader has printed the first line, and some time more, to look for the next one */
static void wait_for_first_line(void)
{
	int len = 0;

	while (len < 4) {
		usleep(1000);
		TEST_ASSERT_EQUAL_INT(0, ioctl(reading.fds[0], FIONREAD, &len));
	}

	usleep(300000);
	TEST_ASSERT_FALSE(__atomic_load_n(&reading.worker.finished, __ATOMIC_SEQ_CST));
}

/* The container starts again at boot, while somebody follows the log of the last run */
static void test_follow_after_boot(void)
{
	static const char zeros[8];

	for (int power_lost = 0; power_lost < 2; power_lost++) {
		const int lock = lock_config();

		ocre_output_reset(output);
		print("one\n");

		if (!power_lost) {
			ocre_output_end(output);
		}

		close_output();
		capture_start();

		if (power_lost) {
			/* The reader comes before the supervisor has opened the log */

			tmp_append("log", zeros, sizeof(zeros));
			start_reading(true);
			wait_for_first_line();
			open_output();
		} else {
			open_output();
			start_reading(true);
			wait_for_first_line();
		}

		print("two\n");
		ocre_output_end(output);
		close(lock);
		TEST_ASSERT_EQUAL_INT(0, finish_reading());
		capture_stop();
		TEST_ASSERT_EQUAL_STRING("one\ntwo\n", reading.text);
		TEST_ASSERT_EQUAL_STRING(power_lost ? "A part of the container log is damaged\n" : "", captured_stderr);
	}
}

/* As the supervisor does it at the end */
static int wait_and_remove(void *arg)
{
	(void)arg;
	ocre_output_wait_for_readers(output);
	close_output();
	remove_files();

	return 0;
}

/* A container with --rm ends while somebody is still reading the first file */
static void test_follow_removed_container(void)
{
	struct worker waiting;
	const int lock = lock_config();

	print_lines(1, 100);
	start_reading(true);
	TEST_ASSERT_TRUE(worker_wait_blocked(&reading.worker));

	/* Now it has the first one open, and is not able to look for the next one */

	print_lines(101, 400);
	ocre_output_end(output);
	worker_start(&waiting, wait_and_remove, NULL);

	/* It ends although the supervisor is there */

	TEST_ASSERT_EQUAL_INT(0, finish_reading());
	check_lines(reading.text, 1, 400);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&waiting));
	close(lock);
}

/* Somebody else has removed it, or the reader was too slow */
static void test_follow_removed_too_early(void)
{
	const int lock = lock_config();

	print_lines(1, 100);
	start_reading(true);
	TEST_ASSERT_TRUE(worker_wait_blocked(&reading.worker));
	print_lines(101, 400);
	ocre_output_end(output);
	close_output();
	remove_files();
	close(lock);

	capture_start();
	TEST_ASSERT_EQUAL_INT(-1, finish_reading());
	capture_stop();
	TEST_ASSERT_EQUAL_STRING("The container was removed before the end of its log was read\n", captured_stderr);
	check_lines(reading.text, 1, 227);
}

/* If the reader has everything, it does not matter that the container is gone */
static void test_follow_removed_after_end(void)
{
	const int lock = lock_config();

	print_lines(1, 100);
	start_reading(true);
	TEST_ASSERT_TRUE(worker_wait_blocked(&reading.worker));
	ocre_output_end(output);
	close_output();
	remove_files();
	close(lock);
	TEST_ASSERT_EQUAL_INT(0, finish_reading());
	check_lines(reading.text, 1, 100);
}

/* A terminal that somebody has stopped never takes the rest */
static void test_wait_for_blocked_reader(void)
{
	const int lock = lock_config();

	print_lines(1, 100);
	start_reading(true);
	TEST_ASSERT_TRUE(worker_wait_blocked(&reading.worker));

	struct timespec start, end;

	clock_gettime(CLOCK_MONOTONIC, &start);
	ocre_output_wait_for_readers(output);
	clock_gettime(CLOCK_MONOTONIC, &end);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(2, end.tv_sec - start.tv_sec);
	ocre_output_end(output);
	TEST_ASSERT_EQUAL_INT(0, finish_reading());
	close(lock);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_log);
	RUN_TEST(test_rotation);
	RUN_TEST(test_print_until_now);
	RUN_TEST(test_failed_write);
	RUN_TEST(test_failed_read);
	RUN_TEST(test_record_that_is_not_complete);
	RUN_TEST(test_failed_rotation);
	RUN_TEST(test_failed_open);
	RUN_TEST(test_damaged_end);
	RUN_TEST(test_damaged_old_file);
	RUN_TEST(test_follow_after_boot);
	RUN_TEST(test_follow_removed_container);
	RUN_TEST(test_follow_removed_too_early);
	RUN_TEST(test_follow_removed_after_end);
	RUN_TEST(test_wait_for_blocked_reader);
	return UNITY_END();
}
