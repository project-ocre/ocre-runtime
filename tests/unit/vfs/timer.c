/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The driver timer, with a clock that the test moves */

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <unity.h>

#include "fail_alloc.h"
#include "mounted.h"
#include "worker.h"

#define MS	    INT64_C(1000000)
#define TEN_YEARS   "315360000000"
#define TEN_YEARS_S "315360000s"

static int64_t added; /* Atomic */

/* The clocks stand still, so that only pass() moves the time. If not, a slow machine could reach the next millisecond
 * between two lines of a test. A test that really waits lets them run. */

static struct timespec stopped_at[2];
static bool running; /* Atomic */

/* The clocks only move in steps of this size, as the ones of a device */
static int64_t step = 1;

int64_t __wrap_ocre_platform_clock_delay(void)
{
	return step - 1;
}

int __real_clock_gettime(clockid_t clock, struct timespec *now);

int __wrap_clock_gettime(clockid_t clock, struct timespec *now)
{
	const int64_t more = __atomic_load_n(&added, __ATOMIC_SEQ_CST);
	int rc = 0;

	if (__atomic_load_n(&running, __ATOMIC_SEQ_CST) || (clock != CLOCK_MONOTONIC && clock != CLOCK_REALTIME)) {
		rc = __real_clock_gettime(clock, now);
	} else {
		*now = stopped_at[clock == CLOCK_REALTIME];
	}

	now->tv_sec += more / 1000000000;
	now->tv_nsec += more % 1000000000;

	if (now->tv_nsec >= 1000000000) {
		now->tv_sec++;
		now->tv_nsec -= 1000000000;
	}

	return rc;
}

static void pass(int64_t ms)
{
	__atomic_add_fetch(&added, ms * MS, __ATOMIC_SEQ_CST);
}

void setUp(void)
{
	added = 0;
	step = 1;
	running = false;
	__real_clock_gettime(CLOCK_MONOTONIC, &stopped_at[0]);
	__real_clock_gettime(CLOCK_REALTIME, &stopped_at[1]);
}

void tearDown(void)
{
	fail_alloc_stop();
	mounted_destroy();
}

static struct ocre_vfs_file *open_timer(const char *device)
{
	TEST_ASSERT_TRUE_MESSAGE(mounted_create(device), device);

	return mounted_file(OCRE_VFS_READ | OCRE_VFS_WRITE, true);
}

static void expect_nothing(struct ocre_vfs_file *file)
{
	char buffer[32];

	TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_read(file, buffer, sizeof(buffer), 0, true, NULL));
}

static void test_options(void)
{
	static const char *const valid[] = {
		"timer",
		"timer,every=1",
		"timer,once=010ms",
		"timer,every=250us",
		"timer,every=1s,after=2",
		"timer,after=1us,every=10s",
		"timer,every=" TEN_YEARS,
		"timer,once=" TEN_YEARS_S,
		"timer,once=" TEN_YEARS "000us",
	};
	static const char *const invalid[] = {
		"timer,every=0",
		"timer,once=0",
		"timer,every",
		"timer,every=1,once=1",
		"timer,every=315360000001",
		"timer,once=x",
		"timer,once=0x10",
		"timer,once=1 ms",
		"timer,once=1m",
		"timer,once=ms",
		"timer,once=-1",
		"timer,once=1sx",
		"timer,after=1",
		"timer,after=1,once=1",
		"timer,every=1,after=0",
		"timer,every=1,after",
		"timer,once=315360001s",
		"timer,once=99999999999999999999",
		"timer,ms=1",
	};

	for (size_t i = 0; i < sizeof(valid) / sizeof(valid[0]); i++) {
		TEST_ASSERT_TRUE_MESSAGE(mounted_create(valid[i]), valid[i]);
		mounted_destroy();
	}

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		TEST_ASSERT_FALSE_MESSAGE(mounted_create(invalid[i]), invalid[i]);
	}
}

static void test_not_running(void)
{
	struct ocre_vfs_file *file = open_timer("timer");
	int64_t timeout;

	mounted_expect(file, "");
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_READ | OCRE_VFS_WRITE, ocre_vfs_poll(file, &timeout));
	pass(3600000);
	mounted_expect(file, "");
	ocre_vfs_close(file);
}

static void test_every(void)
{
	/* The same, started by the option and by a command */

	for (int i = 0; i < 2; i++) {
		struct ocre_vfs_file *file = open_timer(i ? "timer" : "timer,every=1000");
		int64_t timeout;

		if (i) {
			TEST_ASSERT_EQUAL_INT(10, mounted_write(file, "every 1000"));
		}

		expect_nothing(file);
		TEST_ASSERT_EQUAL_INT(OCRE_VFS_WRITE, ocre_vfs_poll(file, &timeout));
		TEST_ASSERT_TRUE(timeout > 900 * MS && timeout <= 1000 * MS);
		pass(800);
		expect_nothing(file);
		pass(200);
		TEST_ASSERT_EQUAL_INT(OCRE_VFS_READ | OCRE_VFS_WRITE, ocre_vfs_poll(file, &timeout));
		mounted_expect(file, "1\n");
		expect_nothing(file);

		/* Late. The next time is not moved because of this. */

		pass(2700);
		mounted_expect(file, "2\n");
		expect_nothing(file);
		pass(300);
		mounted_expect(file, "1\n");

		pass(12345678000);
		mounted_expect(file, "12345678\n");
		ocre_vfs_close(file);
		mounted_destroy();
	}
}

static void test_once(void)
{
	struct ocre_vfs_file *file = open_timer("timer,once=1000");

	expect_nothing(file);
	pass(5000);
	mounted_expect(file, "1\n");
	mounted_expect(file, "");
	ocre_vfs_close(file);

	/* Each file is another timer, which starts when it is opened */

	file = mounted_file(OCRE_VFS_READ, true);
	pass(500);
	struct ocre_vfs_file *other = mounted_file(OCRE_VFS_READ, true);
	pass(500);
	mounted_expect(file, "1\n");
	expect_nothing(other);
	ocre_vfs_close(file);
	ocre_vfs_close(other);
}

/* The first time is different, with the options and with a command */

static void test_after(void)
{
	for (int i = 0; i < 2; i++) {
		struct ocre_vfs_file *file = open_timer(i ? "timer" : "timer,every=1s,after=200ms");

		if (i) {
			TEST_ASSERT_EQUAL_INT(21, mounted_write(file, "every 1s after 200ms\n"));
		}

		pass(100);
		expect_nothing(file);
		pass(100);
		mounted_expect(file, "1\n");
		pass(900);
		expect_nothing(file);
		pass(100);
		mounted_expect(file, "1\n");
		pass(3000);
		mounted_expect(file, "3\n");

		/* Also if it is longer */

		TEST_ASSERT_EQUAL_INT(24, mounted_write(file, "every 100us after 1000ms"));
		pass(900);
		expect_nothing(file);
		ocre_vfs_close(file);
		mounted_destroy();
	}
}

static void test_longest(void)
{
	struct ocre_vfs_file *file = open_timer("timer,once=" TEN_YEARS);

	pass(INT64_C(315360000000) - 1000);
	expect_nothing(file);
	pass(1000);
	mounted_expect(file, "1\n");
	TEST_ASSERT_EQUAL_INT(18, mounted_write(file, "every " TEN_YEARS));
	expect_nothing(file);
	ocre_vfs_close(file);
}

static void test_commands(void)
{
	static const char *const invalid[] = {
		"x",
		"stopp",
		" stop",
		"stop ",
		"every",
		"every ",
		"every  1",
		"every -1",
		"every +1",
		"every 0",
		"every 1x",
		"every 1 ",
		"every 0x10",
		"every 1.5",
		"Every 1",
		"once",
		"once\n5",
		"once 315360000001",
		"once 18446744073709551616",
		"once 1 after 1",
		"every 1 after",
		"every 1 after ",
		"every 1 after 0",
		"every 1  after 1",
		"every 1 after 1 after 1",
		"every 1 ms",
		"every 1S",
		"\n",
	};
	char longest[81];
	struct ocre_vfs_file *file = open_timer("timer,once=1000");

	/* The timer does not change */

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(-EINVAL, mounted_write(file, invalid[i]), invalid[i]);
	}

	pass(1000);
	mounted_expect(file, "1\n");

	/* 80 bytes are too long. With one less, the rest of the text is not lost. */

	memset(longest, '0', sizeof(longest));
	memcpy(longest, "once ", 5);
	strcpy(longest + 76, "1000");
	TEST_ASSERT_EQUAL_INT(-EINVAL, mounted_write(file, longest));
	strcpy(longest + 75, "1000");
	TEST_ASSERT_EQUAL_INT(79, mounted_write(file, longest));
	pass(999);
	expect_nothing(file);
	pass(1);
	mounted_expect(file, "1\n");

	/* With the end of the line. What is after it is the next command: the answer does not count it, so the
	 * program writes it again. It can be longer than a command. */

	TEST_ASSERT_EQUAL_INT(9, mounted_write(file, "once 100\n"));
	TEST_ASSERT_EQUAL_INT(9, mounted_write(file, "once 200\nstop\n"));
	pass(150);
	expect_nothing(file);
	pass(50);
	mounted_expect(file, "1\n");

	memset(longest, '\n', sizeof(longest));
	memcpy(longest, "once 300", 8);
	TEST_ASSERT_EQUAL_INT(9, ocre_vfs_write(file, longest, sizeof(longest), 0, true, NULL));
	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_write(file, longest + 9, sizeof(longest) - 9, 0, true, NULL));
	pass(300);
	mounted_expect(file, "1\n");

	/* A new command also replaces what was not read */

	TEST_ASSERT_EQUAL_INT(8, mounted_write(file, "every 10"));
	pass(100);
	TEST_ASSERT_EQUAL_INT(10, mounted_write(file, "every 1000"));
	expect_nothing(file);
	TEST_ASSERT_EQUAL_INT(5, mounted_write(file, "stop\n"));
	mounted_expect(file, "");

	/* The text does not end with 0 */

	TEST_ASSERT_EQUAL_INT(6, ocre_vfs_write(file, "once 999", 6, 0, true, NULL));
	pass(9);
	mounted_expect(file, "1\n");
	ocre_vfs_close(file);
}

static void test_small_buffer(void)
{
	struct ocre_vfs_file *file = open_timer("timer,every=1");
	char buffer[3];

	pass(150);
	TEST_ASSERT_EQUAL_INT(-EMSGSIZE, ocre_vfs_read(file, buffer, sizeof(buffer), 0, true, NULL));

	/* It is not lost */

	char large[16] = "";

	TEST_ASSERT_GREATER_THAN_INT(3, ocre_vfs_read(file, large, sizeof(large), 0, true, NULL));
	TEST_ASSERT_GREATER_OR_EQUAL_INT(150, atoi(large));
	ocre_vfs_close(file);
}

static int read_one(void *file)
{
	char buffer[32];

	return (int)ocre_vfs_read(file, buffer, sizeof(buffer), 0, false, NULL);
}

/* Who waits notices that another thread changes it */

static void test_change_while_waiting(void)
{
	struct ocre_vfs_file *file = open_timer("timer,once=3600000");
	struct worker worker;

	__atomic_store_n(&running, true, __ATOMIC_SEQ_CST);

	worker_start(&worker, read_one, file);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	TEST_ASSERT_EQUAL_INT(7, mounted_write(file, "once 20"));
	TEST_ASSERT_EQUAL_INT(2, worker_join(&worker));

	TEST_ASSERT_EQUAL_INT(12, mounted_write(file, "once 3600000"));
	worker_start(&worker, read_one, file);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	TEST_ASSERT_EQUAL_INT(4, mounted_write(file, "stop"));
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
	ocre_vfs_close(file);
}

static void test_no_memory(void)
{
	struct ocre_vfs_file *file;

	mounted_create_no_memory("timer,every=1");
	mounted_destroy();
	TEST_ASSERT_TRUE(mounted_create("timer"));

	/* The third one is in the driver */

	fail_alloc_start(3);
	TEST_ASSERT_EQUAL_INT(-ENOMEM, mounted_open(OCRE_VFS_READ, false, &file));
	TEST_ASSERT_TRUE(fail_alloc_stop());
}

/* The clock of the container is better than the one of the driver, as on Zephyr */

static void test_clock_with_steps(void)
{
	char text[8];

	step = 10 * MS;

	for (int i = 0; i < 2; i++) {
		struct ocre_vfs_file *file = open_timer(i ? "timer" : "timer,once=100");

		if (i) {
			TEST_ASSERT_EQUAL_INT(8, ocre_vfs_write(file, "once 100", 8, 0, true, NULL));
		}

		/* The driver sees 100 ms, but maybe it is less */

		pass(100);
		expect_nothing(file);
		pass(10);
		TEST_ASSERT_EQUAL_INT(2, ocre_vfs_read(file, text, sizeof(text), 0, true, NULL));
		ocre_vfs_close(file);
		mounted_destroy();
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_options);
	RUN_TEST(test_not_running);
	RUN_TEST(test_every);
	RUN_TEST(test_once);
	RUN_TEST(test_after);
	RUN_TEST(test_longest);
	RUN_TEST(test_commands);
	RUN_TEST(test_small_buffer);
	RUN_TEST(test_change_while_waiting);
	RUN_TEST(test_no_memory);
	RUN_TEST(test_clock_with_steps);

	return UNITY_END();
}
