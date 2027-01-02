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
			TEST_ASSERT_EQUAL_INT(-EINVAL, write_at(file, data, width, (UINT64_C(1) << 63) + 1));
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

/* Each register belongs to one container, and only to one of its files */

static void test_one_owner(void)
{
	static const struct {
		long offset;
		const char *options;
		bool allowed;
	} others[] = {
		{4, "size=8", false},
		{4, "size=8,ro", false},
		{4, "size=8,width=1", false},
		/* Only a part of them */
		{0, "size=8", false},
		{8, "size=8", false},
		{0, "size=5,width=1", false},
		{11, "size=5,width=1", false},
		/* One is inside of the other */
		{4, "size=4", false},
		{8, "size=4", false},
		{6, "size=1,width=1", false},
		{0, "size=16", false},
		/* They only touch each other */
		{0, "size=4", true},
		{12, "size=4", true},
		{3, "size=1,width=1", true},
	};
	static const char *const owners[] = {"/o=mmio,addr=0x%lx,size=8", "/o=mmio,addr=0x%lx,size=8,ro"};
	char owner[64], other[64];

	for (size_t i = 0; i < 2 * sizeof(others) / sizeof(others[0]); i++) {
		const uintptr_t first = (uintptr_t)&registers[1];

		snprintf(owner, sizeof(owner), owners[i % 2], (unsigned long)(first + 4));
		snprintf(other, sizeof(other), "/x=mmio,addr=0x%lx,%s", (unsigned long)(first + others[i / 2].offset),
			 others[i / 2].options);

		/* In the same container. If this fails, all of them are free again. */

		struct ocre_vfs *both = ocre_vfs_create((const char *[]){owner, other, NULL}, NULL, NULL, NULL);

		TEST_ASSERT_TRUE_MESSAGE(others[i / 2].allowed == (both != NULL), other);
		ocre_vfs_destroy(both);

		/* In two of them */

		struct ocre_vfs *one = ocre_vfs_create((const char *[]){owner, NULL}, NULL, NULL, NULL);
		struct ocre_vfs *two = ocre_vfs_create((const char *[]){other, NULL}, NULL, NULL, NULL);

		TEST_ASSERT_NOT_NULL(one);
		TEST_ASSERT_TRUE_MESSAGE(others[i / 2].allowed == (two != NULL), other);
		ocre_vfs_destroy(one);

		if (!two) {
			two = ocre_vfs_create((const char *[]){other, NULL}, NULL, NULL, NULL);
			TEST_ASSERT_NOT_NULL_MESSAGE(two, other);
		}

		/* The first one was removed first, and its registers are free */

		if (others[i / 2].allowed) {
			one = ocre_vfs_create((const char *[]){owner, NULL}, NULL, NULL, NULL);
			TEST_ASSERT_NOT_NULL(one);
			ocre_vfs_destroy(one);
		}
		ocre_vfs_destroy(two);
	}
}

/* The last register of the memory: the end of the range does not start again at 0 */

static void test_end_of_memory(void)
{
	char devices[2][64];

	snprintf(devices[0], sizeof(devices[0]), "/a=mmio,addr=0x%jx,size=8", (uintmax_t)UINTPTR_MAX - 7);
	snprintf(devices[1], sizeof(devices[1]), "/b=mmio,addr=0x%jx,size=4", (uintmax_t)UINTPTR_MAX - 3);

	/* Without a range in the configuration, both are 0 */

	mmio_start = mmio_end = 0;
	TEST_ASSERT_FALSE(mounted_create("mmio,addr=0,size=1,width=1"));

	mmio_start = 0x1000;
	mmio_end = UINTPTR_MAX;

	/* This one does not exist with 32 bits. With 64 bits, it is not the same as 0x1000, which is also free. */

	struct ocre_vfs *high =
		ocre_vfs_create((const char *[]){"/d=mmio,addr=0x100001000,size=4", NULL}, NULL, NULL, NULL);

	TEST_ASSERT_TRUE((UINTPTR_MAX > UINT32_MAX) == (high != NULL));

	struct ocre_vfs *last = ocre_vfs_create((const char *[]){devices[0], NULL}, NULL, NULL, NULL);
	struct ocre_vfs *first =
		ocre_vfs_create((const char *[]){"/c=mmio,addr=0x1000,size=4", NULL}, NULL, NULL, NULL);

	TEST_ASSERT_TRUE(last && first);
	TEST_ASSERT_NULL(ocre_vfs_create((const char *[]){devices[1], NULL}, NULL, NULL, NULL));
	ocre_vfs_destroy(first);
	ocre_vfs_destroy(last);
	ocre_vfs_destroy(high);

	/* One register more */

	snprintf(devices[0], sizeof(devices[0]), "mmio,addr=0x%jx,size=8", (uintmax_t)UINTPTR_MAX - 3);
	TEST_ASSERT_FALSE(mounted_create(devices[0]));
}

/* What a firmware for a 32-bit processor allows by default. No register is used. */
static void test_all_addresses(void)
{
	static const struct {
		const char *device;
		bool valid;
	} cases[] = {
		{"mmio,addr=0,size=4", true},
		{"mmio,addr=0xfffffffc,size=4", true},
		{"mmio,addr=0xfffffffe,size=2,width=2", true},
		{"mmio,addr=0xffffffff,size=1,width=1", true},
		{"mmio,addr=0,size=0xffffffff,width=1", true},
		{"mmio,addr=4,size=0xfffffffc", true},
		/* One register more */
		{"mmio,addr=0xfffffffc,size=8", false},
		{"mmio,addr=0xfffffffe,size=4,width=2", false},
		{"mmio,addr=0xffffffff,size=2,width=1", false},
		{"mmio,addr=8,size=0xfffffffc", false},
		/* The sum is 0 or more again, with 32 and with 64 bits */
		{"mmio,addr=0x10,size=0xfffffff0", true},
		{"mmio,addr=0x10,size=0xfffffff4", false},
		{"mmio,addr=0x10,size=0xfffffffffffffff0", false},
		{"mmio,addr=0x10,size=0xfffffffffffffffc", false},
		/* The first 32 bits are never left out */
		{"mmio,addr=0x100000000,size=4", false},
		{"mmio,addr=0x140000000,size=4", false},
		{"mmio,addr=0,size=0x100000004", false},
		{"mmio,addr=0x10000000000000000,size=4", false},
	};

	mmio_start = 0;
	mmio_end = UINT32_MAX;

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(cases[i].valid, mounted_create(cases[i].device), cases[i].device);
		mounted_destroy();
	}
}

/* The program knows the width of the registers, so it has to be the same */
static void test_protocol(void)
{
	static const struct {
		const char *options, *word;
	} cases[] = {
		{"size=4,width=1", "width=1"},
		{"size=4,width=2", "width=2"},
		{"size=4,width=4", "width=4"},
		{"size=4", "width=4"},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		for (int read_only = 0; read_only < 2; read_only++) {
			char options[32];

			snprintf(options, sizeof(options), "%s%s", cases[i].options, read_only ? ",ro" : "");
			TEST_ASSERT_TRUE_MESSAGE(mount_registers(0, options), options);

			for (size_t j = 0; j < 3; j++) {
				const bool same = !strcmp(cases[i].word, cases[j].word);

				TEST_ASSERT_EQUAL_INT_MESSAGE(same && !read_only,
							      mounted_fits("registers", cases[j].word), options);
			}

			/* Without a word, it is 4 */

			const bool four = !strcmp(cases[i].word, "width=4");

			TEST_ASSERT_EQUAL_INT_MESSAGE(four && !read_only, mounted_fits("registers", NULL), options);
			TEST_ASSERT_EQUAL_INT_MESSAGE(four, mounted_fits("registers", "ro"), options);
			mounted_destroy();
		}
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_options);
	RUN_TEST(test_access);
	RUN_TEST(test_files);
	RUN_TEST(test_one_owner);
	RUN_TEST(test_end_of_memory);
	RUN_TEST(test_all_addresses);
	RUN_TEST(test_protocol);

	return UNITY_END();
}
