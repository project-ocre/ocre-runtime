/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The driver timerfd, with clocks that the test moves */

#include <errno.h>
#include <string.h>
#include <time.h>

#include <unity.h>

#include <ocre/platform/config.h>

#include "fail_alloc.h"
#include "mounted.h"
#include "shared_time.h"
#include "worker.h"

#define MS	  INT64_C(1000000)
#define S	  (1000 * MS)
#define FOREVER	  INT64_MAX

/* The numbers of the format, as in docs/using/vfs/drivers/timerfd.md */

#define ABSOLUTE  1
#define REALTIME  0
#define MONOTONIC 1

static int64_t added;	   /* Atomic. To both clocks */
static int64_t date_added; /* Atomic. Only to the date, as if somebody changes it */

/* The clocks only move in steps of this size, as the ones of a device */
static int64_t step = 1;

int64_t __wrap_ocre_platform_clock_delay(void)
{
	return step - 1;
}

int __real_clock_gettime(clockid_t clock, struct timespec *now);

int __wrap_clock_gettime(clockid_t clock, struct timespec *now)
{
	int64_t more = shared_time_get(&added);
	const int rc = __real_clock_gettime(clock, now);

	if (clock == CLOCK_REALTIME) {
		more += shared_time_get(&date_added);
	}

	const int64_t sum = now->tv_sec * S + now->tv_nsec + more;

	now->tv_sec = sum / S;
	now->tv_nsec = sum % S;

	return rc;
}

static void pass(int64_t ms)
{
	shared_time_add(&added, ms * MS);
}

static int64_t now_of(clockid_t clock)
{
	struct timespec now;

	TEST_ASSERT_EQUAL_INT(0, clock_gettime(clock, &now));

	return now.tv_sec * S + now.tv_nsec;
}

void setUp(void)
{
	added = 0;
	date_added = 0;
	step = 1;
	TEST_ASSERT_TRUE(mounted_create("timerfd"));
}

void tearDown(void)
{
	fail_alloc_stop();
	mounted_destroy();
}

static struct ocre_vfs_file *open_timer(void)
{
	return mounted_file(OCRE_VFS_READ | OCRE_VFS_WRITE, true);
}

static void put_number(uint8_t *data, uint64_t number, size_t size)
{
	for (size_t i = 0; i < size; i++) {
		data[i] = (uint8_t)(number >> (8 * i));
	}
}

static int write_bytes(struct ocre_vfs_file *file, const uint8_t *data, size_t size)
{
	return (int)ocre_vfs_write(file, data, size, 0, true, NULL);
}

static int set_clock(struct ocre_vfs_file *file, uint32_t clock)
{
	uint8_t data[4];

	put_number(data, clock, sizeof(data));

	return write_bytes(file, data, sizeof(data));
}

/* The last two are what the clocks show in the container */

static int set_with(struct ocre_vfs_file *file, uint64_t flags, int64_t first, int64_t period, int64_t realtime,
		    int64_t monotonic)
{
	const int64_t times[] = {first, period, realtime, monotonic};
	uint8_t data[40];

	put_number(data, flags, 8);

	for (size_t i = 0; i < 4; i++) {
		put_number(data + 8 + 8 * i, (uint64_t)times[i], 8);
	}

	return write_bytes(file, data, sizeof(data));
}

static void set(struct ocre_vfs_file *file, int64_t first, int64_t period)
{
	TEST_ASSERT_EQUAL_INT(40, set_with(file, 0, first, period, -1, -1));
}

static void expect(struct ocre_vfs_file *file, uint64_t count)
{
	uint8_t data[16], expected[8];

	put_number(expected, count, sizeof(expected));
	TEST_ASSERT_EQUAL_INT(8, ocre_vfs_read(file, data, sizeof(data), 0, true, NULL));
	TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, data, sizeof(expected));
}

static void expect_nothing(struct ocre_vfs_file *file)
{
	uint8_t data[8];

	TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_read(file, data, sizeof(data), 0, true, NULL));
}

/* What timerfd_gettime() gets. Up to 500 ms can have passed. */

static void expect_state(struct ocre_vfs_file *file, int64_t left, int64_t period)
{
	struct ocre_vfs_stat st;

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_file_stat(file, &st));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_CHARACTER_DEVICE, st.type);
	TEST_ASSERT_EQUAL_INT64(period, st.size);
	TEST_ASSERT_LESS_OR_EQUAL_INT64(left, (int64_t)st.mtime);
	TEST_ASSERT_GREATER_THAN_INT64(left ? left - 500 * MS : -1, (int64_t)st.mtime);
}

static int64_t get_left(struct ocre_vfs_file *file)
{
	struct ocre_vfs_stat st;

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_file_stat(file, &st));

	return (int64_t)st.mtime;
}

/* With a clock that moves in large steps, the time until the next one does not depend on who has read the last one */
static void test_left_before_and_after_read(void)
{
	step = 40 * S;

	struct ocre_vfs_file *file = open_timer();

	set(file, 1, 100 * S);
	pass(45000);

	const int64_t before = get_left(file);

	expect(file, 1);
	TEST_ASSERT_INT64_WITHIN(20 * S, before, get_left(file));
	ocre_vfs_close(file);
}

static void test_mount(void)
{
	struct ocre_vfs_stat st;

	/* The name does not have the information about a timer */

	TEST_ASSERT_EQUAL_INT(0, mounted_stat("", &st));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_CHARACTER_DEVICE, st.type);
	TEST_ASSERT_EQUAL_INT64(0, st.size);
	TEST_ASSERT_EQUAL_INT64(0, st.mtime);
	TEST_ASSERT_EQUAL_INT(-ENOTDIR, mounted_stat("x", &st));

	mounted_destroy();
	TEST_ASSERT_FALSE(mounted_create("timerfd,every=1"));
}

static void test_not_running(void)
{
	struct ocre_vfs_file *file = open_timer();
	int64_t timeout = 0;

	expect_nothing(file);
	expect_state(file, 0, 0);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_poll(file, &timeout));
	TEST_ASSERT_EQUAL_INT64(OCRE_VFS_FOREVER, timeout);

	/* Without the first time, it does not start. Linux also remembers the interval. */

	set(file, 0, 5 * S);
	pass(100000);
	expect_nothing(file);
	expect_state(file, 0, 5 * S);
	ocre_vfs_close(file);
}

static void test_once(void)
{
	struct ocre_vfs_file *file = open_timer();
	struct ocre_vfs_file *other = open_timer();
	int64_t timeout;

	set(file, 10 * S, 0);
	expect_nothing(file);
	expect_state(file, 10 * S, 0);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_poll(file, &timeout));
	TEST_ASSERT_TRUE(timeout > 9 * S && timeout <= 10 * S);

	pass(4000);
	expect_state(file, 6 * S, 0);
	pass(16000);
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_READ, ocre_vfs_poll(file, &timeout));
	expect_state(file, 0, 0);
	expect(file, 1);

	/* Then it waits, and is not at the end of the file */

	expect_nothing(file);
	expect_state(file, 0, 0);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_poll(file, &timeout));

	/* Each file is another timer */

	expect_nothing(other);
	ocre_vfs_close(file);
	ocre_vfs_close(other);
}

static void test_every(void)
{
	struct ocre_vfs_file *file = open_timer();

	set(file, 2 * S, 10 * S);
	expect_state(file, 2 * S, 10 * S);
	pass(2000);
	expect(file, 1);
	expect_nothing(file);
	expect_state(file, 10 * S, 10 * S);

	/* Late: the next times do not move */

	pass(35000);
	expect_state(file, 5 * S, 10 * S);
	expect(file, 3);
	expect_state(file, 5 * S, 10 * S);
	pass(5000);
	expect(file, 1);

	/* A new time also replaces what was not read */

	pass(20000);
	set(file, S, 0);
	expect_nothing(file);
	pass(1000);
	expect(file, 1);

	/* Stop */

	set(file, S, S);
	pass(10000);
	set(file, 0, 0);
	expect_nothing(file);
	ocre_vfs_close(file);
}

/* The number has more than 32 bits */

static void test_large_count(void)
{
	struct ocre_vfs_file *file = open_timer();
	uint64_t count = 0;

	set(file, 1, 1);
	pass(10000);
	TEST_ASSERT_EQUAL_INT(8, ocre_vfs_read(file, &count, sizeof(count), 0, true, NULL));
	TEST_ASSERT_GREATER_OR_EQUAL_UINT64(10 * S, count);
	TEST_ASSERT_LESS_THAN_UINT64(20 * S, count);
	ocre_vfs_close(file);
}

static void test_longest(void)
{
	struct ocre_vfs_file *file = open_timer();
	int64_t timeout;

	/* "Never" is often written in this way */

	set(file, FOREVER, FOREVER);

	/* 100 years. A time_t with 32 bits ends in 2038. */

	pass(sizeof(time_t) > 4 ? INT64_C(100) * 365 * 24 * 3600 * 1000 : INT64_C(365) * 24 * 3600 * 1000);
	expect_nothing(file);

	set(file, 1, FOREVER);
	pass(1);
	expect(file, 1);
	expect_nothing(file);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_poll(file, &timeout));

	for (uint32_t clock = 0; clock < 2; clock++) {
		TEST_ASSERT_EQUAL_INT(4, set_clock(file, clock));
		TEST_ASSERT_EQUAL_INT(40, set_with(file, ABSOLUTE, FOREVER, FOREVER, 0, 0));
		expect_nothing(file);
		TEST_ASSERT_EQUAL_INT(40, set_with(file, ABSOLUTE, FOREVER, 0, FOREVER, FOREVER));
		expect(file, 1);
		TEST_ASSERT_EQUAL_INT(40, set_with(file, ABSOLUTE, 1, 0, FOREVER, FOREVER));
		expect(file, 1);
	}

	ocre_vfs_close(file);
}

/* An absolute time is one of the clock in the container, which is not always the same as the one here */

static void test_absolute(void)
{
	static const int64_t clocks[] = {0, 100 * S, INT64_C(1000000) * S};

	for (uint32_t clock = 0; clock < 2; clock++) {
		for (size_t i = 0; i < sizeof(clocks) / sizeof(clocks[0]); i++) {
			struct ocre_vfs_file *file = open_timer();
			const int64_t realtime = clock == REALTIME ? clocks[i] : 7;
			const int64_t monotonic = clock == REALTIME ? 7 : clocks[i];

			TEST_ASSERT_EQUAL_INT(4, set_clock(file, clock));
			TEST_ASSERT_EQUAL_INT(40,
					      set_with(file, ABSOLUTE, clocks[i] + 3 * S, 2 * S, realtime, monotonic));
			expect_state(file, 3 * S, 2 * S);
			expect_nothing(file);
			pass(3000);
			expect(file, 1);
			expect_state(file, 2 * S, 2 * S);

			/* In the past: it expired at once, and also after each interval */

			if (clocks[i]) {
				TEST_ASSERT_EQUAL_INT(
					40, set_with(file, ABSOLUTE, clocks[i] - 5 * S, 2 * S, realtime, monotonic));
				expect(file, 3);
				expect_state(file, S, 2 * S);
			}

			TEST_ASSERT_EQUAL_INT(40, set_with(file, ABSOLUTE, 0, 0, realtime, monotonic));
			expect_nothing(file);
			ocre_vfs_close(file);
		}
	}
}

/* Only an absolute time of the real clock moves together with the date, if the containers of the system know the date
 */

#ifdef OCRE_PLATFORM_CONTAINER_WITHOUT_DATE
#define KNOWS_DATE false
#else
#define KNOWS_DATE true
#endif

static void test_date(void)
{
	static const struct {
		uint32_t clock;
		uint64_t flags;
		bool moves;
	} cases[] = {{REALTIME, ABSOLUTE, KNOWS_DATE}, {REALTIME, 0, false}, {MONOTONIC, ABSOLUTE, false}};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		struct ocre_vfs_file *file = open_timer();
		const int64_t realtime = now_of(CLOCK_REALTIME);
		const int64_t monotonic = now_of(CLOCK_MONOTONIC);
		const int64_t now = !cases[i].flags ? 0 : cases[i].clock == REALTIME ? realtime : monotonic;
		int64_t timeout;

		TEST_ASSERT_EQUAL_INT(4, set_clock(file, cases[i].clock));
		TEST_ASSERT_EQUAL_INT(40, set_with(file, cases[i].flags, now + 3600 * S, 600 * S, realtime, monotonic));

		/* Nothing tells that the date has changed, so this one does not wait for longer than a second */

		TEST_ASSERT_EQUAL_INT(0, ocre_vfs_poll(file, &timeout));
		TEST_ASSERT_TRUE(cases[i].moves ? timeout == S : timeout > 3000 * S);

		shared_time_set(&date_added, 3600 * S);
		expect_state(file, (cases[i].moves ? 600 : 3600) * S, 600 * S);

		if (cases[i].moves) {
			expect(file, 1);
		} else {
			expect_nothing(file);
		}

		/* And back */

		shared_time_set(&date_added, 0);
		expect_nothing(file);
		expect_state(file, (cases[i].moves ? 4200 : 3600) * S, 600 * S);
		ocre_vfs_close(file);
	}
}

/* The clock is monotonic if nobody chooses another one. Choosing it stops the timer. */

static void test_clock(void)
{
	struct ocre_vfs_file *file = open_timer();

	TEST_ASSERT_EQUAL_INT(40, set_with(file, ABSOLUTE, 105 * S, S, 0, 100 * S));
	expect_state(file, 5 * S, S);
	TEST_ASSERT_EQUAL_INT(-EINVAL, set_clock(file, 2));
	TEST_ASSERT_EQUAL_INT(-EINVAL, set_clock(file, UINT32_MAX));
	expect_state(file, 5 * S, S);

	TEST_ASSERT_EQUAL_INT(4, set_clock(file, REALTIME));
	expect_state(file, 0, 0);
	TEST_ASSERT_EQUAL_INT(40, set_with(file, ABSOLUTE, 105 * S, S, 98 * S, 100 * S));
	expect_state(file, 7 * S, S);

	TEST_ASSERT_EQUAL_INT(4, set_clock(file, MONOTONIC));
	expect_state(file, 0, 0);
	TEST_ASSERT_EQUAL_INT(40, set_with(file, ABSOLUTE, 105 * S, S, 98 * S, 100 * S));
	expect_state(file, 5 * S, S);
	ocre_vfs_close(file);
}

static void test_invalid(void)
{
	const uint8_t data[64] = {0};
	struct ocre_vfs_file *file = open_timer();

	set(file, 9 * S, S);

	for (size_t size = 1; size <= sizeof(data); size++) {
		if (size != 4 && size != 40) {
			TEST_ASSERT_EQUAL_INT(-EINVAL, write_bytes(file, data, size));
		}
	}

	/* The driver does not get a write of nothing */

	TEST_ASSERT_EQUAL_INT(0, write_bytes(file, data, 0));

	/* Each other flag, and also what has to be 0 */

	for (int bit = 1; bit < 64; bit++) {
		TEST_ASSERT_EQUAL_INT(-EINVAL, set_with(file, UINT64_C(1) << bit, 1, 1, 0, 0));
	}

	TEST_ASSERT_EQUAL_INT(-EINVAL, set_with(file, 0, -1, 0, 0, 0));
	TEST_ASSERT_EQUAL_INT(-EINVAL, set_with(file, 0, INT64_MIN, 0, 0, 0));
	TEST_ASSERT_EQUAL_INT(-EINVAL, set_with(file, 0, 1, -1, 0, 0));
	TEST_ASSERT_EQUAL_INT(-EINVAL, set_with(file, ABSOLUTE, 1, 1, 0, -1));
	TEST_ASSERT_EQUAL_INT(-EINVAL, mounted_write(file, "once 100"));

	/* The timer did not change */

	expect_state(file, 9 * S, S);
	ocre_vfs_close(file);
}

static void test_small_buffer(void)
{
	struct ocre_vfs_file *file = open_timer();
	uint8_t data[7];

	/* As on Linux, also if there is nothing to read, and without waiting */

	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_read(file, data, sizeof(data), 0, false, NULL));
	set(file, S, 0);
	pass(1000);
	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_read(file, data, sizeof(data), 0, true, NULL));
	expect(file, 1);
	ocre_vfs_close(file);
}

static int read_one(void *file)
{
	uint8_t data[8];

	return ocre_vfs_read(file, data, sizeof(data), 0, false, NULL) == 8 ? data[0] : -1;
}

/* Who waits notices that another thread starts or changes it */

static void test_change_while_waiting(void)
{
	struct ocre_vfs_file *file = open_timer();

	for (int i = 0; i < 2; i++) {
		struct worker worker;

		set(file, i ? 3600 * S : 0, 0);
		worker_start(&worker, read_one, file);
		TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
		set(file, 20 * MS, 0);
		TEST_ASSERT_EQUAL_INT(1, worker_join(&worker));
	}

	/* The date changes, and nobody tells the driver. Without a date in the containers, this one would have to wait.
	 */

	struct worker worker;

	if (!KNOWS_DATE) {
		ocre_vfs_close(file);
		return;
	}

	TEST_ASSERT_EQUAL_INT(4, set_clock(file, REALTIME));
	TEST_ASSERT_EQUAL_INT(40, set_with(file, ABSOLUTE, 3601 * S, 0, S, 0));
	worker_start(&worker, read_one, file);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	shared_time_set(&date_added, 3600 * S);
	TEST_ASSERT_EQUAL_INT(1, worker_join(&worker));
	ocre_vfs_close(file);
}

static void test_no_memory(void)
{
	struct ocre_vfs_file *file;

	/* The third one is in the driver */

	fail_alloc_start(3);
	TEST_ASSERT_EQUAL_INT(-ENOMEM, mounted_open(OCRE_VFS_READ, false, &file));
	TEST_ASSERT_TRUE(fail_alloc_stop());
}

/* The clock of the container is better than the one of the driver, as on Zephyr */

static void test_clock_with_steps(void)
{
	struct ocre_vfs_file *file = open_timer();

	step = 10 * S;
	set(file, 100 * S, 0);
	expect_state(file, 100 * S, 0);

	/* The driver sees 100 s, but maybe it is less */

	pass(100000);
	expect_nothing(file);
	expect_state(file, 1, 0);
	pass(10000);
	expect(file, 1);
	expect_state(file, 0, 0);

	set_with(file, ABSOLUTE, 300 * S, 0, 200 * S, 200 * S);
	pass(100000);
	expect_nothing(file);
	pass(10000);
	expect(file, 1);
	ocre_vfs_close(file);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_mount);
	RUN_TEST(test_left_before_and_after_read);
	RUN_TEST(test_not_running);
	RUN_TEST(test_once);
	RUN_TEST(test_every);
	RUN_TEST(test_large_count);
	RUN_TEST(test_longest);
	RUN_TEST(test_absolute);
	RUN_TEST(test_date);
	RUN_TEST(test_clock);
	RUN_TEST(test_invalid);
	RUN_TEST(test_small_buffer);
	RUN_TEST(test_change_while_waiting);
	RUN_TEST(test_no_memory);
	RUN_TEST(test_clock_with_steps);

	return UNITY_END();
}
