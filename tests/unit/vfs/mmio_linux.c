/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The driver mmio on Linux. The devices are usual files, which can be mapped and locked in the same way. The content of
 * "mem" at an offset is the register with this address. Check mmio.c for the rest of the driver.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <unity.h>

#include "fail_alloc.h"
#include "files.h"
#include "mounted.h"

#include "../../../src/vfs/drivers.h"

/* In the directory of the test. Check CMakeLists.txt. */

#define DEV OCRE_LINUX_DEV "/"
#define UIO OCRE_LINUX_UIO "/"

static size_t page;
static int fds;

/* Each register has its own number, and the number of the file is in the highest byte */
static void create_device(const char *name, uint8_t number, size_t pages)
{
	char path[64];

	snprintf(path, sizeof(path), DEV "%s", name);

	FILE *file = fopen(path, "w");
	TEST_ASSERT_NOT_NULL(file);

	for (uint32_t i = 0; i < pages * page / 4; i++) {
		const uint32_t value = (uint32_t)number << 24 | i;

		TEST_ASSERT_EQUAL_INT(1, fwrite(&value, sizeof(value), 1, file));
	}

	fclose(file);
}

static uint32_t read_device(const char *name, size_t offset)
{
	char path[64];
	uint32_t value = 0;

	snprintf(path, sizeof(path), DEV "%s", name);

	const int fd = open(path, O_RDONLY);

	TEST_ASSERT_EQUAL_INT(sizeof(value), pread(fd, &value, sizeof(value), (off_t)offset));
	close(fd);

	return value;
}

/* What the kernel tells about a UIO device */
static void create_map(int device, int map, size_t address, size_t size)
{
	char command[512];

	snprintf(command, sizeof(command),
		 "d=" UIO "uio%d/maps/map%d && mkdir -p $d && echo 0x%zx > $d/addr && echo 0x%zx > $d/size", device,
		 map, address, size);
	TEST_ASSERT_EQUAL_INT(0, system(command));
}

void setUp(void)
{
	page = (size_t)sysconf(_SC_PAGESIZE);
	TEST_ASSERT_EQUAL_INT(0, system("rm -rf " OCRE_LINUX_DEV " " OCRE_LINUX_UIO " && mkdir " OCRE_LINUX_DEV));
	create_device("mem", 1, 8);
	fds = count_open_fds();
}

void tearDown(void)
{
	fail_alloc_stop();
	mounted_destroy();
	TEST_ASSERT_EQUAL_INT(fds, count_open_fds());
}

static const char *device_text(const char *prefix, size_t address, size_t size, const char *options)
{
	static char texts[4][128];
	static int next;
	char *text = texts[next++ % 4];

	snprintf(text, sizeof(texts[0]), "%smmio,addr=0x%zx,size=%zu%s", prefix, address, size, options);

	return text;
}

/* Mount it, and read the register at the offset */
static uint32_t read_register(size_t address, size_t size, size_t offset)
{
	uint32_t value = 0;

	TEST_ASSERT_TRUE(mounted_create(device_text("", address, size, ",ro")));

	struct ocre_vfs_file *file = mounted_file(OCRE_VFS_READ, false);

	TEST_ASSERT_EQUAL_INT(sizeof(value), ocre_vfs_read(file, &value, sizeof(value), offset, false, NULL));
	ocre_vfs_close(file);
	mounted_destroy();

	return value;
}

static void refuses(const char *device, const char *reason)
{
	struct ocre_error error = {0};

	TEST_ASSERT_NULL_MESSAGE(ocre_vfs_create((const char *[]){device, NULL}, NULL, NULL, &error), device);
	TEST_ASSERT_EQUAL_STRING(reason, error.text);
	ocre_error_clear(&error);
}

static void test_mem(void)
{
	/* In the middle of a page, and over the end of it */

	const size_t address = 2 * page - 8;
	const uint32_t number = 1 << 24 | (uint32_t)(address / 4);

	TEST_ASSERT_EQUAL_HEX32(number, read_register(address, 16, 0));
	TEST_ASSERT_EQUAL_HEX32(number + 3, read_register(address, 16, 12));
	TEST_ASSERT_EQUAL_HEX32(1 << 24, read_register(0, 4, 0));

	const uint32_t value = 0x12345678;

	TEST_ASSERT_TRUE(mounted_create(device_text("", address, 16, "")));

	struct ocre_vfs_file *file = mounted_file(OCRE_VFS_READ | OCRE_VFS_WRITE, false);

	TEST_ASSERT_EQUAL_INT(sizeof(value), ocre_vfs_write(file, &value, sizeof(value), 8, false, NULL));
	ocre_vfs_close(file);
	mounted_destroy();
	TEST_ASSERT_EQUAL_HEX32(number + 1, read_device("mem", address + 4));
	TEST_ASSERT_EQUAL_HEX32(value, read_device("mem", address + 8));
	TEST_ASSERT_EQUAL_HEX32(number + 3, read_device("mem", address + 12));
}

static void test_uio(void)
{
	/* The second map of a device is in the second page of its file. The numbers do not have to be in order. */

	create_device("uio3", 3, 2);
	create_map(3, 0, 16 * page, page);
	create_map(3, 1, 32 * page, page);
	TEST_ASSERT_EQUAL_HEX32(3 << 24 | 2, read_register(16 * page + 8, 4, 0));
	TEST_ASSERT_EQUAL_HEX32(3 << 24 | (uint32_t)(page / 4 + 5), read_register(32 * page + 16, 8, 4));

	/* It has priority over all the memory, but only for its own registers */

	create_device("uio10", 10, 1);
	create_map(10, 0, 4 * page, page);
	TEST_ASSERT_EQUAL_HEX32(10 << 24, read_register(4 * page, page, 0));
	TEST_ASSERT_EQUAL_HEX32(1 << 24 | (uint32_t)(5 * page / 4), read_register(5 * page, 4, 0));

	/* Two of them in the same page: always the same one */

	create_device("uio2", 2, 1);
	create_map(2, 0, 4 * page, page);
	TEST_ASSERT_EQUAL_HEX32(2 << 24, read_register(4 * page, page, 0));

	/* If a part is not in the device, others could have it in "mem" */

	refuses(device_text("/f=", 5 * page - 4, 8, ""), "Only some of the registers belong to '" DEV "uio2'");
	refuses(device_text("/f=", 3 * page, 3 * page, ""), "Only some of the registers belong to '" DEV "uio2'");

	/* If it cannot be used, "mem" is not a way around it. Something without a size, as while it is removed, is not
	 * a device.
	 */

	TEST_ASSERT_EQUAL_INT(0, unlink(DEV "uio2"));
	refuses(device_text("/f=", 4 * page, 4, ""), "Cannot use '" DEV "uio2': No such file or directory");
	TEST_ASSERT_EQUAL_INT(0, unlink(UIO "uio2/maps/map0/size"));
	TEST_ASSERT_EQUAL_HEX32(10 << 24, read_register(4 * page, 4, 0));
}

static void test_cannot_be_used(void)
{
	/* It can be opened, but not mapped */

	TEST_ASSERT_EQUAL_INT(0, unlink(DEV "mem"));
	TEST_ASSERT_EQUAL_INT(0, mkfifo(DEV "mem", 0600));
	refuses(device_text("/f=", 0x1000, 4, ""),
		"Cannot use the registers from 0x1000 to 0x1003 of '" DEV "mem': No such device");
	TEST_ASSERT_EQUAL_INT(0, unlink(DEV "mem"));
	refuses(device_text("/f=", 0x1000, 4, ""), "Cannot use '" DEV "mem': No such file or directory");
	create_device("mem", 1, 1);
	mounted_create_no_memory(device_text("", 0, 4, ""));
}

/* Each case is once with the other one in this process, and once in another one, where only the lock prevents it */

static bool mounts_in_child(const char *device)
{
	int status = 0;
	const pid_t pid = fork();

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, pid);

	if (!pid) {
		/* This process does not know the ones of its parent */

		const char *const arguments[] = {"/proc/self/exe", device, NULL};

		execv(arguments[0], (char *const *)arguments);
		_exit(3);
	}

	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));
	TEST_ASSERT_TRUE(WIFEXITED(status) && WEXITSTATUS(status) < 2);

	return !WEXITSTATUS(status);
}

static void test_one_owner(void)
{
	static const struct {
		size_t offset, size;
		const char *options;
		bool allowed;
	} others[] = {
		{16, 16, "", false}, {16, 16, ",ro", false}, {12, 8, "", false},   {28, 8, ",ro", false},
		{20, 4, "", false},  {0, 64, "", false},     {12, 4, ",ro", true}, {32, 4, "", true},
	};

	create_device("uio0", 7, 1);
	create_map(0, 0, 16 * page, page);

	for (size_t i = 0; i < 4 * sizeof(others) / sizeof(others[0]); i++) {
		const size_t base = i % 2 ? 16 * page : page; /* In both devices */
		const char *options = i / 2 % 2 ? ",ro" : "";
		const char *owner = device_text("/f=", base + 16, 16, options);
		const char *other =
			device_text("/f=", base + others[i / 4].offset, others[i / 4].size, others[i / 4].options);
		struct ocre_error error = {0};

		mounted_vfs = ocre_vfs_create((const char *[]){owner, NULL}, NULL, NULL, NULL);
		TEST_ASSERT_NOT_NULL(mounted_vfs);
		TEST_ASSERT_EQUAL_MESSAGE(others[i / 4].allowed, mounts_in_child(other), other);

		struct ocre_vfs *vfs = ocre_vfs_create((const char *[]){other, NULL}, NULL, NULL, NULL);

		TEST_ASSERT_EQUAL_MESSAGE(others[i / 4].allowed, vfs != NULL, other);
		ocre_vfs_destroy(vfs);

		/* The same for a container that does not run */

		TEST_ASSERT_EQUAL_INT_MESSAGE(
			others[i / 4].allowed ? 0 : -EBUSY,
			ocre_vfs_conflict((const char *[]){other, NULL}, (const char *[]){owner, NULL}, &error), other);
		TEST_ASSERT_EQUAL(others[i / 4].allowed, error.text == NULL);
		ocre_error_clear(&error);

		mounted_destroy();
		TEST_ASSERT_TRUE_MESSAGE(mounts_in_child(other), other);
	}
}

static void test_conflict(void)
{
	struct ocre_error error = {0};
	const char *device = device_text("/f=", 0x1000, 32, "");
	const char *part = device_text("/f=", 0x101c, 4, ",ro");
	const char *wrong = "/f=mmio,addr=0x1000";
	const char *devices[] = {"/n=null", device, NULL};
	const char *owner[] = {"/n=null", wrong, part, NULL};

	/* Nothing is opened for this */

	TEST_ASSERT_EQUAL_INT(0, unlink(DEV "mem"));
	TEST_ASSERT_EQUAL_INT(-EBUSY, ocre_vfs_conflict(devices, owner, &error));
	TEST_ASSERT_EQUAL_STRING("A container already has the registers from 0x101c to 0x101f", error.text);
	ocre_error_clear(&error);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_conflict(devices, (const char *[]){"/n=null", wrong, NULL}, &error));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_conflict((const char *[]){wrong, NULL}, owner, &error));

	/* Only some drivers have to be compared */

	TEST_ASSERT_EQUAL_INT(-EBUSY, ocre_vfs_conflict(devices, NULL, &error));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_conflict((const char *[]){"/n=null", "/t=timer", NULL}, NULL, &error));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_conflict(NULL, NULL, &error));
	TEST_ASSERT_NULL(error.text);

	/* It never says that there is no conflict because there is no memory */

	for (int n = 1;; n++) {
		fail_alloc_start(n);

		const int rc = ocre_vfs_conflict(devices, owner, NULL);

		if (!fail_alloc_stop()) {
			TEST_ASSERT_EQUAL_INT(-EBUSY, rc);
			break;
		}

		/* The reason also needs memory, but it does not change the result */

		TEST_ASSERT_TRUE(rc == -ENOMEM || rc == -EBUSY);
	}
}

int main(int argc, char *argv[])
{
	if (argc == 2) {
		/* As the process of another container. Check mounts_in_child(). */

		struct ocre_error error = {0};
		struct ocre_vfs *vfs = ocre_vfs_create((const char *[]){argv[1], NULL}, NULL, NULL, &error);
		const bool busy = error.text && !strncmp(error.text, "A container already has the registers", 37);

		ocre_error_clear(&error);
		ocre_vfs_destroy(vfs);

		return vfs ? 0 : busy ? 1 : 2;
	}

	UNITY_BEGIN();
	RUN_TEST(test_mem);
	RUN_TEST(test_uio);
	RUN_TEST(test_cannot_be_used);
	RUN_TEST(test_one_owner);
	RUN_TEST(test_conflict);

	return UNITY_END();
}
