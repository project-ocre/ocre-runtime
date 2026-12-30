/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The file with the settings of an image */

#include <errno.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include <unity.h>

#include "fail_alloc.h"

#include "oci/info.h"

#define HEX_1	"1111111111111111111111111111111111111111111111111111111111111111"
#define HEX_2	"2222222222222222222222222222222222222222222222222222222222222222"

/* What is always there */
#define MINIMUM "platform=wasip1/wasm\0program=hello.wasm\0program_layer=" HEX_1 "\0"

static struct ocre_oci_info info;
static char *data;

void setUp(void)
{
	memset(&info, 0, sizeof(info));
	data = NULL;
}

void tearDown(void)
{
	ocre_oci_info_clear(&info);
	free(data);
}

/* The size of a literal has one more zero at its end, which is not a part of the file */
#define DECODE(text) ocre_oci_info_decode(text, sizeof(text) - 1, &info)

#define ASSERT_INVALID(text)                                                                                           \
	do {                                                                                                           \
		errno = 0;                                                                                             \
		TEST_ASSERT_EQUAL_INT(-1, DECODE(text));                                                               \
		TEST_ASSERT_EQUAL_INT(EINVAL, errno);                                                                  \
		ocre_oci_info_clear(&info);                                                                            \
	} while (0)

/* These names are in files that exist, so this text must never change. New ones can be added. */

static void test_format(void)
{
	static const char expected[] = "platform=wasip1/wasm/lime1\0"
				       "created=2026-12-29T10:00:00Z\0"
				       "runtime=wamr/wasip1\0"
				       "aot=5\0"
				       "workdir=/data\0"
				       "program=bin/hello.wasm\0"
				       "program_layer=" HEX_2 "\0"
				       "program_offset=512\0"
				       "program_size=25830\0"
				       "size=18446744073709551615\0"
				       "others=3\0"
				       "layer=" HEX_1 "\0"
				       "layer=" HEX_2 "\0"
				       "compressed=" HEX_1 ".gz\0"
				       "entrypoint=/bin/hello.wasm\0"
				       "entrypoint=-v\0"
				       "cmd=\0"
				       "cmd=a=b c\0"
				       "env=HOME=/\0"
				       "volume=/data\0"
				       "port=80/tcp\0"
				       "need=clock=/dev/tick:timer\0"
				       "label=org.opencontainers.image.title=Hello\0";
	size_t len;

	TEST_ASSERT_EQUAL_INT(0, DECODE(expected));
	TEST_ASSERT_EQUAL_STRING("wasip1/wasm/lime1", info.platform);
	TEST_ASSERT_EQUAL_STRING("2026-12-29T10:00:00Z", info.created);
	TEST_ASSERT_EQUAL_STRING("wamr/wasip1", info.runtime);
	TEST_ASSERT_EQUAL_STRING("5", info.aot);
	TEST_ASSERT_EQUAL_STRING("/data", info.workdir);
	TEST_ASSERT_EQUAL_STRING("bin/hello.wasm", info.program);
	TEST_ASSERT_EQUAL_STRING(HEX_2, info.program_layer);
	TEST_ASSERT_EQUAL_UINT64(512, info.program_offset);
	TEST_ASSERT_EQUAL_UINT64(25830, info.program_size);
	TEST_ASSERT_EQUAL_UINT64(UINT64_MAX, info.size);
	TEST_ASSERT_EQUAL_UINT64(3, info.others);
	TEST_ASSERT_EQUAL_STRING(HEX_1, info.layers[0]);
	TEST_ASSERT_EQUAL_STRING(HEX_2, info.layers[1]);
	TEST_ASSERT_NULL(info.layers[2]);
	TEST_ASSERT_EQUAL_STRING(HEX_1 ".gz", info.compressed[0]);
	TEST_ASSERT_EQUAL_STRING("/bin/hello.wasm", info.entrypoint[0]);
	TEST_ASSERT_EQUAL_STRING("-v", info.entrypoint[1]);
	TEST_ASSERT_EQUAL_STRING("", info.command[0]);
	TEST_ASSERT_EQUAL_STRING("a=b c", info.command[1]);
	TEST_ASSERT_EQUAL_STRING("HOME=/", info.environment[0]);
	TEST_ASSERT_EQUAL_STRING("/data", info.volumes[0]);
	TEST_ASSERT_EQUAL_STRING("80/tcp", info.ports[0]);
	TEST_ASSERT_EQUAL_STRING("clock=/dev/tick:timer", info.needs[0]);
	TEST_ASSERT_EQUAL_STRING("org.opencontainers.image.title=Hello", info.labels[0]);

	data = ocre_oci_info_encode(&info, &len);
	TEST_ASSERT_NOT_NULL(data);
	TEST_ASSERT_EQUAL_size_t(sizeof(expected) - 1, len);
	TEST_ASSERT_EQUAL_MEMORY(expected, data, len);
}

static void test_minimum(void)
{
	TEST_ASSERT_EQUAL_INT(0, DECODE(MINIMUM));
	TEST_ASSERT_NULL(info.created);
	TEST_ASSERT_NULL(info.entrypoint);
	TEST_ASSERT_EQUAL_UINT64(0, info.size);
}

/* A Wasm OCI Artifact has only the program, and the name of the image is its name */

static void test_artifact(void)
{
	TEST_ASSERT_EQUAL_INT(0, DECODE("platform=wasip1/wasm\0program_layer=" HEX_1 "\0"));
	TEST_ASSERT_NULL(info.program);
}

/* A newer Ocre has written the file */

static void test_unknown_name(void)
{
	TEST_ASSERT_EQUAL_INT(0, DECODE(MINIMUM "layers=x\0lay=x\0new=1\0"));
	TEST_ASSERT_NULL(info.layers);
}

static void test_damaged(void)
{
	ASSERT_INVALID("");
	ASSERT_INVALID("program=hello.wasm\0program_layer=" HEX_1 "\0");
	ASSERT_INVALID("platform=wasip1/wasm\0program=hello.wasm\0");
	ASSERT_INVALID(MINIMUM "platform=wasip1/wasm\0");
	ASSERT_INVALID(MINIMUM "nothing\0");

	/* The end is missing */

	ASSERT_INVALID(MINIMUM "size=1");
}

static void test_numbers(void)
{
	ASSERT_INVALID(MINIMUM "size=\0");
	ASSERT_INVALID(MINIMUM "size=-1\0");
	ASSERT_INVALID(MINIMUM "size=+1\0");
	ASSERT_INVALID(MINIMUM "size= 1\0");
	ASSERT_INVALID(MINIMUM "size=1k\0");
	ASSERT_INVALID(MINIMUM "size=18446744073709551616\0");
}

/* This is not a damaged file, and an image would be removed for that */

static void test_no_memory(void)
{
	bool failed = true;

	for (int n = 1; failed; n++) {
		errno = 0;
		fail_alloc_start(n);

		const int rc = DECODE(MINIMUM "layer=" HEX_1 "\0layer=" HEX_2 "\0");

		failed = fail_alloc_stop();
		TEST_ASSERT_EQUAL_INT(failed ? -1 : 0, rc);
		TEST_ASSERT_EQUAL_INT(failed ? ENOMEM : 0, errno);
		ocre_oci_info_clear(&info);
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_format);
	RUN_TEST(test_minimum);
	RUN_TEST(test_artifact);
	RUN_TEST(test_unknown_name);
	RUN_TEST(test_damaged);
	RUN_TEST(test_numbers);
	RUN_TEST(test_no_memory);
	return UNITY_END();
}
