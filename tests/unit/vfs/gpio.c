/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The driver gpio, with the functions of Zephyr in zephyr/fake_gpio.c */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <unity.h>

#include "fail_alloc.h"
#include "fake_gpio.h"
#include "mounted.h"
#include "worker.h"

#include "../../../src/vfs/drivers.h"

#define PIN "gpio,port=port0,pin=1"

void setUp(void)
{
	memset(&fake_gpio, 0, sizeof(fake_gpio));
}

void tearDown(void)
{
	fail_alloc_stop();
	mounted_destroy();

	/* Nobody uses the interrupt anymore */

	TEST_ASSERT_EQUAL_INT(0, fake_gpio_callbacks());
	TEST_ASSERT_EQUAL_INT(0, fake_gpio_pending());
}

static struct ocre_vfs_file *open_file(const char *path, int flags)
{
	struct ocre_vfs_file *file = NULL;

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, mounted_open_path(path, flags, false, &file), path);

	return file;
}

static void test_options(void)
{
	static const char *const invalid[] = {
		"gpio",
		"gpio,port=port0",
		"gpio,pin=1",
		"gpio,port=missing,pin=1",
		"gpio,port=uart0,pin=1",
		"gpio,port=broken,pin=1",
		"gpio,port=port0,pin=4",
		"gpio,port=port0,pin=32",
		"gpio,port=port0,pin=x",
		"gpio,port=port0,pin",
		PIN ",out=1",
		PIN ",low=1",
		PIN ",pull",
		PIN ",pull=left",
		PIN ",edge",
		PIN ",edge=sharp",
		PIN ",out,edge=both",
		PIN ",high",
		"gpio,name",
		"gpio,name=",
		"gpio,name=led",
		"gpio,name=led2,out",
		"gpio,name=port0,pin=1",
		"gpio,name=led1,out",
		"gpio,name=led0,out,edge=both",
		"gpio,name=led0,low",
		"gpio,name=led0,pull=up",
		"gpio,name=led0,pin=1",
		"gpio,name=led0,port=port0",
	};
	static const struct {
		const char *device;
		gpio_flags_t flags, interrupt;
	} valid[] = {
		{PIN, GPIO_INPUT, 0},
		{PIN ",out", GPIO_OUTPUT_INACTIVE, 0},
		{PIN ",out,low", GPIO_OUTPUT_INACTIVE | GPIO_ACTIVE_LOW, 0},
		{PIN ",low,pull=up", GPIO_INPUT | GPIO_ACTIVE_LOW | GPIO_PULL_UP, 0},
		{PIN ",pull=down", GPIO_INPUT | GPIO_PULL_DOWN, 0},
		{PIN ",edge=rising", GPIO_INPUT, GPIO_INT_EDGE_TO_ACTIVE},
		{PIN ",edge=falling", GPIO_INPUT, GPIO_INT_EDGE_TO_INACTIVE},
		{PIN ",edge=both,low", GPIO_INPUT | GPIO_ACTIVE_LOW, GPIO_INT_EDGE_BOTH},
	};
	static const struct {
		const char *device;
		int pin;
		gpio_flags_t flags, interrupt;
	} named[] = {
		{"gpio,name=led0,out", 1, GPIO_OUTPUT_INACTIVE | GPIO_ACTIVE_LOW, 0},
		{"gpio,name=led0", 1, GPIO_INPUT | GPIO_ACTIVE_LOW, 0},
		{"gpio,edge=rising,name=sw0", 2, GPIO_INPUT | GPIO_ACTIVE_LOW | GPIO_PULL_UP, GPIO_INT_EDGE_TO_ACTIVE},
	};

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		TEST_ASSERT_FALSE_MESSAGE(mounted_create(invalid[i]), invalid[i]);
	}

	for (size_t i = 0; i < sizeof(valid) / sizeof(valid[0]); i++) {
		setUp();
		TEST_ASSERT_TRUE_MESSAGE(mounted_create(valid[i].device), valid[i].device);
		TEST_ASSERT_EQUAL_INT(1, fake_gpio.pin);
		TEST_ASSERT_EQUAL_HEX32_MESSAGE(valid[i].flags, fake_gpio.flags, valid[i].device);
		TEST_ASSERT_EQUAL_HEX32_MESSAGE(valid[i].interrupt, fake_gpio.interrupt, valid[i].device);
		mounted_destroy();
	}

	/* Everything else comes from the devicetree */

	for (size_t i = 0; i < sizeof(named) / sizeof(named[0]); i++) {
		setUp();
		TEST_ASSERT_TRUE_MESSAGE(mounted_create(named[i].device), named[i].device);
		TEST_ASSERT_EQUAL_INT(named[i].pin, fake_gpio.pin);
		TEST_ASSERT_EQUAL_HEX32_MESSAGE(named[i].flags, fake_gpio.flags, named[i].device);
		TEST_ASSERT_EQUAL_HEX32_MESSAGE(named[i].interrupt, fake_gpio.interrupt, named[i].device);
		mounted_destroy();
	}
}

static void test_mount_fails(void)
{
	mounted_create_no_memory(PIN ",edge=both");
	mounted_destroy();
	fake_gpio.configure_error = -EIO;
	TEST_ASSERT_FALSE(mounted_create(PIN));
	fake_gpio.configure_error = 0;

	/* The callback does not stay there */

	fake_gpio.callback_error = -EIO;
	TEST_ASSERT_FALSE(mounted_create(PIN ",edge=both"));
	fake_gpio.callback_error = 0;
	fake_gpio.interrupt_error = -ENOTSUP;
	TEST_ASSERT_FALSE(mounted_create(PIN ",edge=both"));
	TEST_ASSERT_EQUAL_INT(0, fake_gpio_callbacks());
	fake_gpio.interrupt_error = 0;

	/* After each error, the pin is free again */

	TEST_ASSERT_TRUE(mounted_create(PIN ",edge=both"));
}

/* An input, an output and an input with edge: what is in the directory, and how it can be opened */

static void test_open(void)
{
	static const struct {
		const char *device;
		int writable; /* What an open of "value" for writing returns */
		int edge;     /* The same for "edge" for reading, and what stat() returns */
	} pins[] = {
		{PIN, -EACCES, -ENOENT},
		{PIN ",out", 0, -ENOENT},
		{PIN ",edge=both", -EACCES, 0},
	};
	struct ocre_vfs_file *file;
	struct ocre_vfs_stat st;
	char name[8];

	for (size_t i = 0; i < sizeof(pins) / sizeof(pins[0]); i++) {
		const bool has_edge = !pins[i].edge;

		TEST_ASSERT_TRUE(mounted_create(pins[i].device));
		TEST_ASSERT_EQUAL_INT(0, mounted_stat("", &st));
		TEST_ASSERT_EQUAL_INT(OCRE_VFS_DIRECTORY, st.type);
		TEST_ASSERT_EQUAL_INT(0, mounted_stat("value", &st));
		TEST_ASSERT_TRUE(st.type == OCRE_VFS_REGULAR_FILE && st.size == 2);
		TEST_ASSERT_EQUAL_INT(pins[i].edge, mounted_stat("edge", &st));
		TEST_ASSERT_TRUE(!has_edge || st.type == OCRE_VFS_CHARACTER_DEVICE);

		TEST_ASSERT_EQUAL_INT(0, mounted_readdir("", 0, name, sizeof(name)));
		TEST_ASSERT_EQUAL_STRING("value", name);
		TEST_ASSERT_EQUAL_INT(pins[i].edge, mounted_readdir("", 1, name, sizeof(name)));
		TEST_ASSERT_EQUAL_STRING(has_edge ? "edge" : "value", name);
		TEST_ASSERT_EQUAL_INT(-ENOENT, mounted_readdir("", 2, name, sizeof(name)));
		TEST_ASSERT_EQUAL_INT(-ENAMETOOLONG, mounted_readdir("", 0, name, 5));
		TEST_ASSERT_EQUAL_INT(-ENOTDIR, mounted_readdir("value", 0, name, sizeof(name)));
		TEST_ASSERT_EQUAL_INT(-ENOENT, mounted_readdir("x", 0, name, sizeof(name)));

		TEST_ASSERT_EQUAL_INT(-EISDIR, mounted_open(OCRE_VFS_READ, false, &file));
		TEST_ASSERT_EQUAL_INT(-EISDIR, mounted_open(OCRE_VFS_WRITE, false, &file));
		TEST_ASSERT_EQUAL_INT(-ENOENT, mounted_open_path("x", OCRE_VFS_READ, false, &file));
		TEST_ASSERT_EQUAL_INT(-ENOENT, mounted_open_path("value/x", OCRE_VFS_READ, false, &file));
		TEST_ASSERT_EQUAL_INT(-ENOENT, mounted_stat("x", &st));

		for (int flags = OCRE_VFS_WRITE; flags <= (OCRE_VFS_READ | OCRE_VFS_WRITE); flags++) {
			TEST_ASSERT_EQUAL_INT(pins[i].writable, mounted_open_path("value", flags, false, &file));
			if (!pins[i].writable) {
				ocre_vfs_close(file);
			}
			TEST_ASSERT_EQUAL_INT(has_edge ? -EACCES : -ENOENT,
					      mounted_open_path("edge", flags, false, &file));
		}

		fail_alloc_start(3);
		TEST_ASSERT_EQUAL_INT(-ENOMEM, mounted_open_path("value", OCRE_VFS_READ, false, &file));
		TEST_ASSERT_TRUE(fail_alloc_stop());
		mounted_destroy();
	}
}

static void test_input(void)
{
	char buffer[4] = "";
	int64_t timeout;

	TEST_ASSERT_TRUE(mounted_create(PIN));

	struct ocre_vfs_file *file = open_file("value", OCRE_VFS_READ);

	mounted_expect(file, "0\n");
	fake_gpio.level = 1;
	mounted_expect(file, "1\n");
	TEST_ASSERT_EQUAL_INT(1, ocre_vfs_read(file, buffer, 1, 0, false, NULL));
	TEST_ASSERT_EQUAL_STRING("1", buffer);
	TEST_ASSERT_EQUAL_INT(1, ocre_vfs_read(file, buffer, 4, 1, false, NULL));
	TEST_ASSERT_EQUAL_STRING("\n", buffer);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_read(file, buffer, 4, 2, false, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_read(file, buffer, 4, UINT64_C(1) << 63, false, NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_READ, ocre_vfs_poll(file, &timeout));
	fake_gpio.get_error = -EIO;
	TEST_ASSERT_EQUAL_INT(-EIO, ocre_vfs_read(file, buffer, 4, 0, false, NULL));
	ocre_vfs_close(file);
}

static void test_output(void)
{
	static const char *const invalid[] = {"2", "\n", "01", "on", " 1", "1 ", "toggled", "a long text", "\n1\n"};
	int64_t timeout;

	fake_gpio.level = 1;
	TEST_ASSERT_TRUE(mounted_create(PIN ",out"));
	TEST_ASSERT_EQUAL_INT(0, fake_gpio.level);

	struct ocre_vfs_file *file = open_file("value", OCRE_VFS_READ | OCRE_VFS_WRITE);
	struct ocre_vfs_file *other = open_file("value", OCRE_VFS_WRITE);

	mounted_expect(file, "0\n");
	TEST_ASSERT_EQUAL_INT(1, mounted_write(file, "1"));
	TEST_ASSERT_EQUAL_INT(1, fake_gpio.level);
	mounted_expect(file, "1\n");
	TEST_ASSERT_EQUAL_INT(7, mounted_write(other, "toggle\n"));
	TEST_ASSERT_EQUAL_INT(0, fake_gpio.level);
	mounted_expect(file, "0\n");
	TEST_ASSERT_EQUAL_INT(6, mounted_write(file, "toggle"));
	TEST_ASSERT_EQUAL_INT(1, fake_gpio.level);

	/* Only the first line. The answer says where the next one begins, so the program writes it again. */

	TEST_ASSERT_EQUAL_INT(2, mounted_write(file, "0\n1\n"));
	TEST_ASSERT_EQUAL_INT(0, fake_gpio.level);
	TEST_ASSERT_EQUAL_INT(2, mounted_write(file, "1\ntoggle\ntoggle\n"));
	TEST_ASSERT_EQUAL_INT(1, fake_gpio.level);

	/* Nothing is not a command, and the driver is not asked */

	TEST_ASSERT_EQUAL_INT(0, mounted_write(file, ""));
	TEST_ASSERT_EQUAL_INT(1, fake_gpio.level);

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(-EINVAL, mounted_write(file, invalid[i]), invalid[i]);
	}

	/* It keeps the last one that worked */

	fake_gpio.set_error = -EIO;
	TEST_ASSERT_EQUAL_INT(-EIO, mounted_write(file, "0"));
	mounted_expect(file, "1\n");
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_READ | OCRE_VFS_WRITE, ocre_vfs_poll(file, &timeout));
	ocre_vfs_close(file);
	ocre_vfs_close(other);

	/* The pin does not change when the container is removed */

	mounted_destroy();
	TEST_ASSERT_EQUAL_INT(1, fake_gpio.level);
}

static int toggle(void *file)
{
	for (int i = 0; i < 5000; i++) {
		if (mounted_write(file, "toggle") != 6) {
			return -1;
		}
	}

	return 0;
}

/* Each one changes the pin, also if two threads do it at the same time. The driver has no lock for this: the core never
 * calls two of its functions together. */

static void test_toggle_together(void)
{
	struct worker worker;

	TEST_ASSERT_TRUE(mounted_create(PIN ",out"));

	struct ocre_vfs_file *file = open_file("value", OCRE_VFS_WRITE);
	struct ocre_vfs_file *other = open_file("value", OCRE_VFS_WRITE);

	worker_start(&worker, toggle, file);
	TEST_ASSERT_EQUAL_INT(0, toggle(other));
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
	TEST_ASSERT_EQUAL_INT(0, fake_gpio.unchanged);
	ocre_vfs_close(file);
	ocre_vfs_close(other);
}

static int read_one(void *file)
{
	char buffer[4];

	return ocre_vfs_read(file, buffer, sizeof(buffer), 0, false, NULL) == 2 ? buffer[0] : -1;
}

static void test_edge(void)
{
	struct worker worker;
	char buffer[4];
	int64_t timeout;

	TEST_ASSERT_TRUE(mounted_create(PIN ",edge=both"));

	/* What happened before opening it does not count */

	fake_gpio_change(1);
	fake_gpio_run_work();

	struct ocre_vfs_file *file = open_file("edge", OCRE_VFS_READ);
	struct ocre_vfs_file *other = open_file("edge", OCRE_VFS_READ);

	TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_read(file, buffer, 4, 0, true, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_poll(file, &timeout));
	TEST_ASSERT_TRUE(timeout == OCRE_VFS_FOREVER);

	worker_start(&worker, read_one, file);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	fake_gpio_change(0);

	/* The interrupt does not wake up the container by itself, but the work queue does */

	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	fake_gpio_run_work();
	TEST_ASSERT_EQUAL_INT('0', worker_join(&worker));

	/* Each file gets the change */

	TEST_ASSERT_EQUAL_INT(OCRE_VFS_READ, ocre_vfs_poll(other, &timeout));
	TEST_ASSERT_EQUAL_INT(-EMSGSIZE, ocre_vfs_read(other, buffer, 1, 0, true, NULL));
	mounted_expect(other, "0\n");
	TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_read(other, buffer, 4, 0, true, NULL));

	/* Several changes are one, with the last level. Reading the level in the other file does not take them away. */

	struct ocre_vfs_file *value = open_file("value", OCRE_VFS_READ);

	fake_gpio_change(1);
	fake_gpio_change(0);
	mounted_expect(value, "0\n");
	fake_gpio_change(1);
	mounted_expect(value, "1\n");
	mounted_expect(value, "1\n");
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_READ, ocre_vfs_poll(value, &timeout));
	ocre_vfs_close(value);
	mounted_expect(file, "1\n");
	TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_read(file, buffer, 4, 0, true, NULL));

	/* The work is still pending when the files are closed and the container is removed */

	TEST_ASSERT_EQUAL_INT(1, fake_gpio_pending());
	ocre_vfs_close(file);
	fake_gpio_run_work();
	ocre_vfs_close(other);
	fake_gpio_change(0);
	TEST_ASSERT_EQUAL_INT(1, fake_gpio_pending());
	mounted_destroy();
	TEST_ASSERT_EQUAL_HEX32(GPIO_INT_DISABLE, fake_gpio.interrupt);
}

static struct ocre_vfs *create_container(const char *device, const char *other)
{
	return ocre_vfs_create((const char *[]){device, other, NULL}, NULL, NULL, NULL);
}

/* A pin belongs to one container, and only to one of its files. The options do not matter. */

static void test_one_owner(void)
{
	static const char *const same[] = {
		PIN,
		PIN ",out",
		PIN ",low",
		PIN ",pull=up",
		PIN ",edge=both",
		PIN ",edge=rising",
		"gpio,name=led0",
		"gpio,name=led0,out",
	};
	static const size_t count = sizeof(same) / sizeof(same[0]);
	char first[64], second[64];

	for (size_t i = 0; i < count * count; i++) {
		setUp();
		snprintf(first, sizeof(first), "/first=%s", same[i / count]);
		snprintf(second, sizeof(second), "/second=%s", same[i % count]);

		/* When this fails, the pin is free again */

		TEST_ASSERT_NULL_MESSAGE(create_container(first, second), second);
		TEST_ASSERT_EQUAL_INT(0, fake_gpio_callbacks());

		struct ocre_vfs *owner = create_container(first, NULL);
		const struct fake_gpio before = fake_gpio;

		TEST_ASSERT_NOT_NULL_MESSAGE(owner, first);
		fake_gpio.level = 1;
		TEST_ASSERT_NULL_MESSAGE(create_container(second, NULL), second);
		TEST_ASSERT_EQUAL_INT(1, fake_gpio.level);
		TEST_ASSERT_EQUAL_HEX32_MESSAGE(before.flags, fake_gpio.flags, second);
		TEST_ASSERT_EQUAL_HEX32_MESSAGE(before.interrupt, fake_gpio.interrupt, second);
		TEST_ASSERT_EQUAL_MEMORY(before.callbacks, fake_gpio.callbacks, sizeof(before.callbacks));

		/* Another pin of the same port is free, and removing its container does not release the first one */

		struct ocre_vfs *neighbor = create_container("/x=gpio,name=sw0,edge=both", NULL);

		TEST_ASSERT_NOT_NULL(neighbor);
		ocre_vfs_destroy(neighbor);
		TEST_ASSERT_NULL_MESSAGE(create_container(second, NULL), second);

		ocre_vfs_destroy(owner);
		owner = create_container(second, NULL);
		TEST_ASSERT_NOT_NULL_MESSAGE(owner, second);
		ocre_vfs_destroy(owner);
	}
}

/* The one who waits still gets the changes after another container was refused */

static void test_refused(void)
{
	TEST_ASSERT_TRUE(mounted_create(PIN ",edge=both"));

	struct ocre_vfs_file *file = open_file("edge", OCRE_VFS_READ);

	TEST_ASSERT_NULL(create_container("/x=" PIN ",edge=both", NULL));
	TEST_ASSERT_NULL(create_container("/x=" PIN ",out", NULL));
	fake_gpio_change(1);
	fake_gpio_run_work();
	mounted_expect(file, "1\n");
	ocre_vfs_close(file);
}

static void test_protocol(void)
{
	static const struct {
		const char *device;
		bool in, out, edge;
	} cases[] = {
		{PIN, true, false, false},
		{PIN ",out", false, true, false},
		{PIN ",edge=both", true, false, true},
		{PIN ",edge=rising", true, false, true},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		TEST_ASSERT_TRUE(mounted_create(cases[i].device));
		TEST_ASSERT_TRUE(mounted_fits("pin", NULL));
		TEST_ASSERT_EQUAL_INT(cases[i].in, mounted_fits("pin", "in"));
		TEST_ASSERT_EQUAL_INT(cases[i].out, mounted_fits("pin", "out"));
		TEST_ASSERT_EQUAL_INT(cases[i].edge, mounted_fits("pin", "edge"));
		TEST_ASSERT_FALSE(mounted_fits("file", NULL));
		mounted_destroy();
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_options);
	RUN_TEST(test_mount_fails);
	RUN_TEST(test_open);
	RUN_TEST(test_input);
	RUN_TEST(test_output);
	RUN_TEST(test_toggle_together);
	RUN_TEST(test_edge);
	RUN_TEST(test_one_owner);
	RUN_TEST(test_refused);
	RUN_TEST(test_protocol);

	return UNITY_END();
}
