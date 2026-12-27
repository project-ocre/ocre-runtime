/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The driver gpio with a platform that has a file descriptor for the changes of a pin, as NuttX. The one of this test
 * is an event. Check gpio.c for the rest of the driver.
 */

#include <errno.h>
#include <string.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/platform/event.h>
#include <ocre/platform/gpio.h>

#include "mounted.h"
#include "worker.h"

#include "../../../src/vfs/drivers.h"

struct ocre_platform_gpio {
	int event;
	int level;
	unsigned int pending; /* Changed by the test, and read by the threads */
	unsigned int changes;
};

static struct ocre_platform_gpio fake;
static struct ocre_platform_gpio_options given;
static int opened;
static int open_error;

int ocre_platform_gpio_open(const struct ocre_platform_gpio_options *options, struct ocre_platform_gpio **pin,
			    struct ocre_error *error)
{
	if (open_error) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no pin '%s'", options->name);
		return open_error;
	}

	given = *options;
	memset(&fake, 0, sizeof(fake));
	fake.event = ocre_platform_event_create();
	TEST_ASSERT_TRUE(fake.event >= 0);
	*pin = &fake;
	opened++;

	return 0;
}

void ocre_platform_gpio_close(struct ocre_platform_gpio *pin)
{
	close(pin->event);
	opened--;
}

int ocre_platform_gpio_get(struct ocre_platform_gpio *pin)
{
	return __atomic_load_n(&pin->level, __ATOMIC_SEQ_CST);
}

int ocre_platform_gpio_set(struct ocre_platform_gpio *pin, bool active)
{
	__atomic_store_n(&pin->level, active, __ATOMIC_SEQ_CST);

	return 0;
}

unsigned int ocre_platform_gpio_changes(struct ocre_platform_gpio *pin, int *fd)
{
	ocre_platform_event_drain(pin->event);
	pin->changes += __atomic_exchange_n(&pin->pending, 0, __ATOMIC_SEQ_CST);
	*fd = pin->event;

	return pin->changes;
}

static void change(int level)
{
	__atomic_store_n(&fake.level, level, __ATOMIC_SEQ_CST);
	__atomic_fetch_add(&fake.pending, 1, __ATOMIC_SEQ_CST);
	ocre_platform_event_raise(fake.event);
}

void setUp(void)
{
	open_error = 0;
}

void tearDown(void)
{
	mounted_destroy();
	TEST_ASSERT_EQUAL_INT(0, opened);
}

static void test_options(void)
{
	TEST_ASSERT_TRUE(mounted_create("gpio,name=button,edge=falling"));
	TEST_ASSERT_TRUE(!given.output && !given.active_low);
	TEST_ASSERT_EQUAL_INT(OCRE_PLATFORM_GPIO_EDGE_FALLING, given.edge);
	TEST_ASSERT_EQUAL_INT(OCRE_PLATFORM_GPIO_PULL_NONE, given.pull);
	mounted_destroy();

	/* A platform can have more than 32 pins in a port */

	TEST_ASSERT_TRUE(mounted_create("gpio,port=chip,pin=53,low,pull=down,out"));
	TEST_ASSERT_NULL(given.name);
	TEST_ASSERT_EQUAL_UINT32(53, given.number);
	TEST_ASSERT_TRUE(given.output && given.active_low);
	TEST_ASSERT_EQUAL_INT(OCRE_PLATFORM_GPIO_EDGE_NONE, given.edge);
	TEST_ASSERT_EQUAL_INT(OCRE_PLATFORM_GPIO_PULL_DOWN, given.pull);
	mounted_destroy();

	TEST_ASSERT_FALSE(mounted_create("gpio,port=chip,pin=4294967296"));
	open_error = -ENOTSUP;
	TEST_ASSERT_FALSE(mounted_create("gpio,name=button"));
}

static int read_one(void *file)
{
	char buffer[4];

	return ocre_vfs_read(file, buffer, sizeof(buffer), 0, false, NULL) == 2 ? buffer[0] : -1;
}

static void test_edge(void)
{
	char buffer[4];
	struct worker workers[2];

	TEST_ASSERT_TRUE(mounted_create("gpio,name=button,edge=both"));

	/* What happened before opening it does not count */

	change(1);

	struct ocre_vfs_file *files[2];

	TEST_ASSERT_EQUAL_INT(0, mounted_open_path("edge", OCRE_VFS_READ, false, &files[0]));
	TEST_ASSERT_EQUAL_INT(0, mounted_open_path("edge", OCRE_VFS_READ, false, &files[1]));

	TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_read(files[0], buffer, 4, 0, true, NULL));

	/* There is only one event for all of them, but each file gets the change */

	for (int i = 0; i < 100; i++) {
		int level = i % 2;

		worker_start(&workers[0], read_one, files[0]);
		worker_start(&workers[1], read_one, files[1]);

		/* Also if one of them does not wait yet */

		if (i % 10 == 0) {
			TEST_ASSERT_TRUE(worker_wait_blocked(&workers[0]));
			TEST_ASSERT_TRUE(worker_wait_blocked(&workers[1]));
		}

		change(level);
		TEST_ASSERT_EQUAL_INT('0' + level, worker_join(&workers[0]));
		TEST_ASSERT_EQUAL_INT('0' + level, worker_join(&workers[1]));
	}

	/* One takes the event, while the other one waits */

	worker_start(&workers[1], read_one, files[1]);
	TEST_ASSERT_TRUE(worker_wait_blocked(&workers[1]));
	change(0);
	TEST_ASSERT_EQUAL_INT('0', read_one(files[0]));
	TEST_ASSERT_EQUAL_INT('0', worker_join(&workers[1]));
	TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_read(files[0], buffer, 4, 0, true, NULL));

	/* The last one is closed first */

	ocre_vfs_close(files[1]);
	change(1);
	TEST_ASSERT_EQUAL_INT('1', read_one(files[0]));
	ocre_vfs_close(files[0]);
}

int main(void)
{
	/* Not with an assertion, which needs a test that it can end */

	if (ocre_vfs_register_driver(&ocre_vfs_gpio_driver)) {
		return 1;
	}

	UNITY_BEGIN();
	RUN_TEST(test_options);
	RUN_TEST(test_edge);

	return UNITY_END();
}
