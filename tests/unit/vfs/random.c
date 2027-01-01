/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The driver random, with a system that does what the test wants */

#include <errno.h>
#include <string.h>

#include <unity.h>

/* The firmware of the boards has the real one too. There, board_wrap.c calls this one. */
#ifdef OCRE_TEST_BOARD_DIRECTORY
#define ocre_platform_random_try __wrap_ocre_platform_random_try
#endif

#include <ocre/platform/random.h>

#include "fail_alloc.h"
#include "mounted.h"
#include "worker.h"

#define LIMIT 256
#define MS    INT64_C(1000000)

/* What the system answers if the numbers have to be secure. The others always work, except with broken. Atomic, because
 * a test changes it while another thread waits. */

static int secure_result;
static bool broken;
static int calls;
static uint8_t next_number;

/* This replaces the one of the library. The numbers are 1, 2, 3... */

int ocre_platform_random_try(void *buffer, size_t size, bool secure)
{
	uint8_t *bytes = buffer;

	__atomic_add_fetch(&calls, 1, __ATOMIC_SEQ_CST);

	const int rc = secure ? __atomic_load_n(&secure_result, __ATOMIC_SEQ_CST) : broken ? -ENODEV : 0;

	for (size_t i = 0; !rc && i < size; i++) {
		bytes[i] = ++next_number;
	}

	return rc;
}

static void set_result(int rc)
{
	__atomic_store_n(&secure_result, rc, __ATOMIC_SEQ_CST);
}

void setUp(void)
{
	set_result(0);
	broken = false;
	calls = 0;
	next_number = 0;
}

void tearDown(void)
{
	fail_alloc_stop();
	mounted_destroy();
}

static ssize_t read_now(struct ocre_vfs_file *file, void *buffer, size_t size)
{
	return ocre_vfs_read(file, buffer, size, 0, true, NULL);
}

static int read_and_wait(void *file)
{
	uint8_t buffer[LIMIT + 1];

	return (int)ocre_vfs_read(file, buffer, sizeof(buffer), 0, false, NULL);
}

static struct ocre_vfs_file *open_random(const char *device)
{
	TEST_ASSERT_TRUE_MESSAGE(mounted_create(device), device);

	return mounted_file(OCRE_VFS_READ | OCRE_VFS_WRITE, false);
}

static void expect_events(struct ocre_vfs_file *file, int events)
{
	int64_t timeout;

	TEST_ASSERT_EQUAL_INT(events, ocre_vfs_poll(file, &timeout));

	/* Nothing else tells when the system is ready, so who waits has to look again soon */

	if (!(events & OCRE_VFS_READ)) {
		TEST_ASSERT_TRUE(timeout > 0 && timeout <= 1000 * MS);
	}
}

static void test_options(void)
{
	static const char *const invalid[] = {"random,nowait=1", "random,nonblock", "random,nowait,nowait", "random,"};

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		TEST_ASSERT_FALSE_MESSAGE(mounted_create(invalid[i]), invalid[i]);
	}

	TEST_ASSERT_TRUE(mounted_create("random"));
	mounted_destroy();
	TEST_ASSERT_TRUE(mounted_create("random,nowait"));
}

/* Each read returns new numbers, and never more than the limit */

static void test_read(void)
{
	static const size_t sizes[] = {1, 16, LIMIT - 1, LIMIT, LIMIT + 1, 1000};
	static const char *const devices[] = {"random", "random,nowait"};

	for (int i = 0; i < 2; i++) {
		struct ocre_vfs_file *file = open_random(devices[i]);

		for (size_t j = 0; j < sizeof(sizes) / sizeof(sizes[0]); j++) {
			uint8_t buffer[1000] = {0};
			const size_t expected = sizes[j] < LIMIT ? sizes[j] : LIMIT;

			next_number = 0;
			TEST_ASSERT_EQUAL_INT(expected, read_now(file, buffer, sizes[j]));

			for (size_t k = 0; k < sizeof(buffer); k++) {
				TEST_ASSERT_EQUAL_UINT8(k < expected ? k + 1 : 0, buffer[k]);
			}
		}

		TEST_ASSERT_EQUAL_INT(0, read_now(file, NULL, 0));
		ocre_vfs_close(file);
		mounted_destroy();
	}
}

/* What is written does not reach the system */

static void test_write(void)
{
	struct ocre_vfs_file *file = open_random("random");
	const int before = calls;

	TEST_ASSERT_EQUAL_INT(5, mounted_write(file, "hello"));
	TEST_ASSERT_EQUAL_INT(before, calls);
	ocre_vfs_close(file);
}

static void test_stat(void)
{
	struct ocre_vfs_stat st;
	struct ocre_vfs_file *file = open_random("random");

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_file_stat(file, &st));
	TEST_ASSERT_TRUE(st.type == OCRE_VFS_CHARACTER_DEVICE && !st.size);
	TEST_ASSERT_EQUAL_INT(0, mounted_stat("", &st));
	TEST_ASSERT_EQUAL_INT(-ENOTDIR, mounted_stat("x", &st));
	ocre_vfs_close(file);
}

/* The system has no source of numbers for keys. The reason has to name the option that works. */

static void test_never_secure(void)
{
	struct ocre_error error = {0};
	uint8_t buffer[4];

	set_result(-ENOTSUP);
	TEST_ASSERT_NULL(ocre_vfs_create((const char *[]){"/f=random", NULL}, NULL, NULL, &error));
	TEST_ASSERT_NOT_NULL(strstr(error.text, "option nowait"));
	ocre_error_clear(&error);

	struct ocre_vfs_file *file = open_random("random,nowait");

	expect_events(file, OCRE_VFS_READ | OCRE_VFS_WRITE);
	TEST_ASSERT_EQUAL_INT(sizeof(buffer), read_now(file, buffer, sizeof(buffer)));
	ocre_vfs_close(file);
}

static void test_not_ready(void)
{
	uint8_t buffer[4];
	int64_t timeout;

	set_result(-EAGAIN);

	struct ocre_vfs_file *file = open_random("random");
	struct ocre_vfs_file *other = mounted_file(OCRE_VFS_READ, true);

	TEST_ASSERT_EQUAL_INT(-EAGAIN, read_now(file, buffer, sizeof(buffer)));
	expect_events(file, OCRE_VFS_WRITE);
	TEST_ASSERT_EQUAL_INT(5, mounted_write(file, "hello"));

	set_result(0);
	expect_events(file, OCRE_VFS_READ | OCRE_VFS_WRITE);
	TEST_ASSERT_EQUAL_INT(sizeof(buffer), read_now(file, buffer, sizeof(buffer)));

	/* From now on, nobody asks the system again, also not for the other files */

	const int before = calls;

	TEST_ASSERT_EQUAL_INT(OCRE_VFS_READ | OCRE_VFS_WRITE, ocre_vfs_poll(file, &timeout));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_READ | OCRE_VFS_WRITE, ocre_vfs_poll(other, &timeout));
	TEST_ASSERT_EQUAL_INT(before, calls);
	ocre_vfs_close(file);
	ocre_vfs_close(other);
	mounted_destroy();

	/* This one never waits */

	set_result(-EAGAIN);
	file = open_random("random,nowait");
	expect_events(file, OCRE_VFS_READ | OCRE_VFS_WRITE);
	TEST_ASSERT_EQUAL_INT(sizeof(buffer), read_now(file, buffer, sizeof(buffer)));
	ocre_vfs_close(file);
}

/* The system becomes ready while a container waits. Nothing wakes it up, so it has to look by itself. */

static void test_ready_while_waiting(void)
{
	struct worker worker;

	set_result(-EAGAIN);

	struct ocre_vfs_file *file = open_random("random");

	worker_start(&worker, read_and_wait, file);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	set_result(0);
	TEST_ASSERT_EQUAL_INT(LIMIT, worker_join(&worker));
	ocre_vfs_close(file);
}

static void test_end_while_waiting(void)
{
	struct worker worker;

	set_result(-EAGAIN);

	struct ocre_vfs_file *file = open_random("random");

	worker_start(&worker, read_and_wait, file);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	ocre_vfs_interrupt(mounted_vfs);
	TEST_ASSERT_EQUAL_INT(-EINTR, worker_join(&worker));
	ocre_vfs_close(file);
}

/* The container always gets the same error. Who creates it gets the one of the system. */

static void test_failure(void)
{
	uint8_t buffer[4];

	set_result(-ENODEV);
	broken = true;
	TEST_ASSERT_FALSE(mounted_create("random"));
	TEST_ASSERT_FALSE(mounted_create("random,nowait"));

	set_result(-EAGAIN);

	struct ocre_vfs_file *file = open_random("random");

	set_result(-ENODEV);

	/* Who waits has to notice it */

	expect_events(file, OCRE_VFS_READ | OCRE_VFS_WRITE);
	TEST_ASSERT_EQUAL_INT(-EIO, read_now(file, buffer, sizeof(buffer)));

	/* Only this read has failed */

	set_result(0);
	TEST_ASSERT_EQUAL_INT(sizeof(buffer), read_now(file, buffer, sizeof(buffer)));
	set_result(-EINVAL);
	TEST_ASSERT_EQUAL_INT(-EIO, read_now(file, buffer, sizeof(buffer)));
	ocre_vfs_close(file);
}

static void test_no_memory(void)
{
	mounted_create_no_memory("random,nowait");
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_options);
	RUN_TEST(test_read);
	RUN_TEST(test_write);
	RUN_TEST(test_stat);
	RUN_TEST(test_never_secure);
	RUN_TEST(test_not_ready);
	RUN_TEST(test_ready_while_waiting);
	RUN_TEST(test_end_while_waiting);
	RUN_TEST(test_failure);
	RUN_TEST(test_no_memory);

	return UNITY_END();
}
