/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The settings of a container that are saved, as described in docs/how-it-works/StateInformation.md */

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <unity.h>

#include "container_config.h"

#include "fail_alloc.h"

static char *data;
static size_t data_len;
static struct ocre_container_config config;

static const struct ocre_container_config full = {
	.image = "image.wasm",
	.runtime = "wamr/wasip1",
	.entrypoint = "/other.wasm",
	.detached = true,
	.auto_remove = true,
	.interactive = true,
	.restart = "on-failure:3",
	.argv = (char *[]){"a", "", "two\nlines", NULL},
	.envp = (char *[]){"A=B=C", NULL},
	.capabilities = (char *[]){"filesystem", "networking", NULL},
	.mounts = (char *[]){"/a:/b", NULL},
	.devices = (char *[]){"/dev/null=null", "/a=driver,option=5", NULL},
};

/* There are files with this. If this fails, a new version cannot load the containers that an old one saved. */
static const char full_encoded[] = "image=image.wasm\0"
				   "runtime=wamr/wasip1\0"
				   "entrypoint=/other.wasm\0"
				   "detached=1\0"
				   "auto_remove=1\0"
				   "interactive=1\0"
				   "restart=on-failure:3\0"
				   "arg=a\0"
				   "arg=\0"
				   "arg=two\nlines\0"
				   "env=A=B=C\0"
				   "capability=filesystem\0"
				   "capability=networking\0"
				   "mount=/a:/b\0"
				   "device=/dev/null=null\0"
				   "device=/a=driver,option=5";

void setUp(void)
{
	data = NULL;
	memset(&config, 0, sizeof(config));
}

void tearDown(void)
{
	fail_alloc_stop();
	free(data);
	ocre_container_config_clear(&config);
}

/* Copy to the heap, with the exact size, so the address sanitizer catches any read beyond the end */
static int decode(const char *encoded, size_t len)
{
	char *copy = malloc(len ? len : 1);
	TEST_ASSERT_NOT_NULL(copy);
	memcpy(copy, encoded, len);

	ocre_container_config_clear(&config);

	int rc = ocre_container_config_decode(copy, len, &config);
	free(copy);

	return rc;
}

static void assert_equal_arrays(char *const *expected, char *const *actual)
{
	size_t i;

	TEST_ASSERT_NOT_NULL(actual);

	for (i = 0; expected[i]; i++) {
		TEST_ASSERT_EQUAL_STRING(expected[i], actual[i]);
	}

	TEST_ASSERT_NULL(actual[i]);
}

static void test_encode(void)
{
	data = ocre_container_config_encode(&full, &data_len);
	TEST_ASSERT_NOT_NULL(data);
	TEST_ASSERT_EQUAL_size_t(sizeof(full_encoded), data_len);
	TEST_ASSERT_EQUAL_MEMORY(full_encoded, data, data_len);
}

static void test_decode(void)
{
	TEST_ASSERT_EQUAL_INT(0, decode(full_encoded, sizeof(full_encoded)));
	TEST_ASSERT_EQUAL_STRING(full.image, config.image);
	TEST_ASSERT_EQUAL_STRING(full.runtime, config.runtime);
	TEST_ASSERT_EQUAL_STRING(full.entrypoint, config.entrypoint);
	TEST_ASSERT_TRUE(config.detached);
	TEST_ASSERT_TRUE(config.auto_remove);
	TEST_ASSERT_TRUE(config.interactive);
	TEST_ASSERT_EQUAL_STRING(full.restart, config.restart);
	assert_equal_arrays(full.argv, config.argv);
	assert_equal_arrays(full.envp, config.envp);
	assert_equal_arrays(full.capabilities, config.capabilities);
	assert_equal_arrays(full.mounts, config.mounts);
	assert_equal_arrays(full.devices, config.devices);
}

static void test_defaults(void)
{
	const struct ocre_container_config minimal = {.argv = (char *[]){NULL}};

	data = ocre_container_config_encode(&minimal, &data_len);
	TEST_ASSERT_NOT_NULL(data);
	TEST_ASSERT_EQUAL_size_t(0, data_len);

	TEST_ASSERT_EQUAL_INT(0, decode(data, data_len));
	TEST_ASSERT_NULL(config.image);
	TEST_ASSERT_NULL(config.runtime);
	TEST_ASSERT_NULL(config.entrypoint);
	TEST_ASSERT_FALSE(config.detached);
	TEST_ASSERT_FALSE(config.auto_remove);
	TEST_ASSERT_FALSE(config.interactive);
	TEST_ASSERT_NULL(config.restart);
	TEST_ASSERT_NULL(config.argv);
}

static void test_decode_from_other_versions(void)
{
	/* In any order, and with settings that we do not know */

	static const char encoded[] = "restart=always\0arg=a\0images=x\0image=x\0detached=0\0arg=b\0im=x\0=\0new=";

	TEST_ASSERT_EQUAL_INT(0, decode(encoded, sizeof(encoded)));
	TEST_ASSERT_EQUAL_STRING("x", config.image);
	TEST_ASSERT_FALSE(config.detached);
	assert_equal_arrays((char *[]){"a", "b", NULL}, config.argv);
}

static void test_decode_invalid(void)
{
	static const char *const invalid[] = {"image", "detached=yes", "detached=", "auto_remove=2", ""};

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		errno = 0;
		TEST_ASSERT_EQUAL_INT_MESSAGE(-1, decode(invalid[i], strlen(invalid[i]) + 1), invalid[i]);
		TEST_ASSERT_EQUAL_INT(EINVAL, errno);
	}

	static const char twice[] = "image=a\0image=b";
	TEST_ASSERT_EQUAL_INT(-1, decode(twice, sizeof(twice)));

	/* Truncated. It is only valid at the end of a setting. */

	for (size_t len = 1; len < sizeof(full_encoded); len++) {
		TEST_ASSERT_EQUAL_INT(full_encoded[len - 1] ? -1 : 0, decode(full_encoded, len));
	}
}

static void test_without_memory(void)
{
	fail_alloc_start(1);
	TEST_ASSERT_NULL(ocre_container_config_encode(&full, &data_len));
	TEST_ASSERT_TRUE(fail_alloc_stop());

	for (int n = 1;; n++) {
		fail_alloc_start(n);
		int rc = ocre_container_config_decode(full_encoded, sizeof(full_encoded), &config);

		if (!fail_alloc_stop()) {
			TEST_ASSERT_EQUAL_INT(0, rc);
			TEST_ASSERT_GREATER_THAN_INT(9, n);
			break;
		}

		TEST_ASSERT_EQUAL_INT(-1, rc);
		TEST_ASSERT_EQUAL_INT(ENOMEM, errno);
		ocre_container_config_clear(&config);
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_encode);
	RUN_TEST(test_decode);
	RUN_TEST(test_defaults);
	RUN_TEST(test_decode_from_other_versions);
	RUN_TEST(test_decode_invalid);
	RUN_TEST(test_without_memory);
	return UNITY_END();
}
