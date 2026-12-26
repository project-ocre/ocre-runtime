/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The driver mmio, with the memory of the test as registers */

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <unity.h>

#include "fail_alloc.h"
#include "mounted.h"

#include "../../../src/vfs/drivers.h"

/* The only addresses that are allowed. Check CMakeLists.txt and the linker option there. */

uintptr_t mmio_start, mmio_end;

static uint32_t registers[4 + 2];

void setUp(void)
{
	for (int i = 0; i < 6; i++) {
		registers[i] = 0x03020100 + 0x10101010 * i;
	}

	mmio_start = (uintptr_t)&registers[1];
	mmio_end = (uintptr_t)&registers[5] - 1;
}

void tearDown(void)
{
	fail_alloc_stop();
	mounted_destroy();

	/* What is before and after them never changes */

	TEST_ASSERT_EQUAL_HEX32(0x03020100, registers[0]);
	TEST_ASSERT_EQUAL_HEX32(0x53525150, registers[5]);
}

static bool mount_registers(long offset, const char *options)
{
	char device[128];

	snprintf(device, sizeof(device), "mmio,addr=0x%lx,%s", (unsigned long)((uintptr_t)&registers[1] + offset),
		 options);

	return mounted_create(device);
}

static void test_options(void)
{
	static const struct {
		long offset;
		const char *options;
		bool valid;
	} cases[] = {
		{0, "size=16", true},
		{0, "size=0x10,width=1", true},
		{12, "size=4,width=4", true},
		{15, "size=1,width=1", true},
		{14, "size=2,width=2,ro", true},
		/* Out of the range */
		{-4, "size=4", false},
		{16, "size=4", false},
		{0, "size=20", false},
		{4, "size=16", false},
		{0, "size=0xfffffffffffffffc", false},
		{0, "size=18446744073709551615,width=1", false},
		/* Not a multiple of the width */
		{1, "size=4", false},
		{2, "size=4", false},
		{0, "size=6", false},
		{1, "size=2,width=2", false},
		{0, "size=3,width=2", false},
		{0, "size=0", false},
		{0, "size=x", false},
		{0, "size=12,width=0", false},
		{0, "size=12,width=3", false},
		{0, "size=8,width=8", false},
		{0, "size=4,ro=1", false},
		{0, "width=4", false},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(cases[i].valid, mount_registers(cases[i].offset, cases[i].options),
					      cases[i].options);
		mounted_destroy();
	}

	TEST_ASSERT_FALSE(mounted_create("mmio,size=4"));
	TEST_ASSERT_FALSE(mounted_create("mmio,addr=x,size=4"));

	/* Each allocation fails once */

	for (int n = 1;; n++) {
		fail_alloc_start(n);

		const bool mounted = mount_registers(0, "size=4");

		if (!fail_alloc_stop()) {
			TEST_ASSERT_TRUE(mounted);
			break;
		}

		TEST_ASSERT_FALSE(mounted);
	}
}

static int read_at(struct ocre_vfs_file *file, void *data, size_t size, uint64_t offset)
{
	return (int)ocre_vfs_read(file, data, size, offset, false, NULL);
}

static int write_at(struct ocre_vfs_file *file, const void *data, size_t size, uint64_t offset)
{
	return (int)ocre_vfs_write(file, data, size, offset, false, NULL);
}

static void test_access(void)
{
	static const int widths[] = {1, 2, 4};

	for (size_t i = 0; i < sizeof(widths) / sizeof(widths[0]); i++) {
		const int width = widths[i];
		char options[32];
		uint8_t data[64] = {0};

		setUp();
		snprintf(options, sizeof(options), "size=16,width=%d", width);
		TEST_ASSERT_TRUE(mount_registers(0, options));

		struct ocre_vfs_file *file = mounted_file(OCRE_VFS_READ | OCRE_VFS_WRITE, false);

		/* The buffer does not need to be aligned */

		TEST_ASSERT_EQUAL_INT(16, read_at(file, data + 1, 16, 0));
		TEST_ASSERT_EQUAL_MEMORY(&registers[1], data + 1, 16);
		TEST_ASSERT_EQUAL_INT(width, read_at(file, data, width, 16 - width));
		TEST_ASSERT_EQUAL_MEMORY((char *)&registers[5] - width, data, width);

		memset(data, 0xee, sizeof(data));
		TEST_ASSERT_EQUAL_INT(width, write_at(file, data + 1, width, 4));
		TEST_ASSERT_EQUAL_MEMORY(data, &registers[2], width);
		TEST_ASSERT_EQUAL_HEX8(0x53 - 0x20, ((uint8_t *)&registers[3])[3]);

		/* Only until the end */

		TEST_ASSERT_EQUAL_INT(8, read_at(file, data, 64, 8));
		TEST_ASSERT_EQUAL_INT(0, read_at(file, data, 4, 16));
		TEST_ASSERT_EQUAL_INT(0, read_at(file, data, 4, UINT64_MAX - 3));
		TEST_ASSERT_EQUAL_INT(4, write_at(file, data, 64, 12));
		TEST_ASSERT_EQUAL_INT(-ENOSPC, write_at(file, data, 4, 16));
		TEST_ASSERT_EQUAL_INT(-ENOSPC, write_at(file, data, 4, UINT64_C(1) << 32));

		if (width > 1) {
			TEST_ASSERT_EQUAL_INT(-EINVAL, read_at(file, data, width, 1));
			TEST_ASSERT_EQUAL_INT(-EINVAL, read_at(file, data, width + 1, 0));
			TEST_ASSERT_EQUAL_INT(-EINVAL, write_at(file, data, width, 1));
			TEST_ASSERT_EQUAL_INT(-EINVAL, write_at(file, data, 1, 0));
			TEST_ASSERT_EQUAL_INT(-EINVAL, write_at(file, data, width, UINT64_MAX));
		}

		ocre_vfs_close(file);
		mounted_destroy();
	}
}

static void test_files(void)
{
	struct ocre_vfs_file *file;
	struct ocre_vfs_stat st;

	TEST_ASSERT_TRUE(mount_registers(0, "size=8,ro"));
	TEST_ASSERT_EQUAL_INT(-EROFS, mounted_open(OCRE_VFS_WRITE, false, &file));
	TEST_ASSERT_EQUAL_INT(-EROFS, mounted_open(OCRE_VFS_READ | OCRE_VFS_WRITE, false, &file));
	ocre_vfs_close(mounted_file(OCRE_VFS_READ, false));
	TEST_ASSERT_EQUAL_INT(0, mounted_stat("", &st));
	TEST_ASSERT_TRUE(st.type == OCRE_VFS_REGULAR_FILE && st.size == 8);
	TEST_ASSERT_EQUAL_INT(-ENOTDIR, mounted_stat("x", &st));
	TEST_ASSERT_EQUAL_INT(-ENOTDIR, ocre_vfs_mmio_driver.open(NULL, "x", NULL));
}

int main(void)
{
	/* Not with an assertion, which needs a test that it can end */

	if (ocre_vfs_register_driver(&ocre_vfs_mmio_driver)) {
		return 1;
	}

	UNITY_BEGIN();
	RUN_TEST(test_options);
	RUN_TEST(test_access);
	RUN_TEST(test_files);

	return UNITY_END();
}
