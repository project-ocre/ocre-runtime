/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ocre/platform/config.h>

#include "../../../src/ocre/oci/digest.h"
#include "../../../src/ocre/oci/info.h"
#include "../../../src/ocre/oci/names.h"
#include "../../../src/ocre/oci/reference.h"
#include "capture.h"
#include "ocre_fixture.h"

struct ocre_context *context;

void ocre_fixture_set_up(void)
{
	static const struct ocre_runtime_vtable *const runtimes[] = {&fake_minimal_vtable, NULL};

	context = NULL;

	fake_runtime_reset();
	tmp_dir_create();

	TEST_ASSERT_EQUAL_INT(0, ocre_initialize(runtimes));

	context = ocre_create_context(tmp_dir, NULL);
	TEST_ASSERT_NOT_NULL(context);
	store_image(tmp_dir, "image.wasm", NULL);
}

#ifdef OCRE_TEST_BOARD_DIRECTORY
void config_directory_create(void)
{
}
#else
static char old_directory[512];

void config_directory_create(void)
{
	static const char *const parts[] = {"src", "src/ocre", "src/ocre/etc", "src/ocre/etc/ocre"};

	TEST_ASSERT_EQUAL_STRING(CONFIG_OCRE_CONFIG_DIRECTORY, CONFIG_DIRECTORY);
	TEST_ASSERT_NOT_NULL(getcwd(old_directory, sizeof(old_directory)));
	TEST_ASSERT_EQUAL_INT(0, chdir(tmp_dir));

	for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
		tmp_mkdir(parts[i]);
	}
}
#endif

/* Different for each name */
static void get_digits(const char *name, char *digits)
{
	uint32_t hash = 2166136261U;

	for (; *name; name++) {
		hash = (hash ^ (unsigned char)*name) * 16777619U;
	}

	for (int i = 0; i < 64; i += 8) {
		sprintf(digits + i, "%08x", (unsigned int)hash);
	}
}

const char *store_image(const char *workdir, const char *name, const struct ocre_oci_info *info)
{
	static OCRE_TEST_THREAD_LOCAL char digest[OCRE_OCI_DIGEST_TEXT_SIZE + 1];
	char path[128], digits[65];
	size_t len;
	uint8_t bytes[OCRE_OCI_DIGEST_SIZE];
	struct ocre_oci_info all = info ? *info : (struct ocre_oci_info){0};

	get_digits(name, digits);
	snprintf(digest, sizeof(digest), "sha256:%s", digits);
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_digest_parse(digest, bytes));

	all.platform = "wasip1/wasm";
	all.program = all.program ? all.program : "image.wasm";
	all.program_layer = all.program_layer ? all.program_layer : digits;
	all.program_size = 1;
	all.layers = (char *[]){all.program_layer, NULL};
	all.entrypoint = all.entrypoint || all.command ? all.entrypoint : (char *[]){"/image.wasm", NULL};

	char *data = ocre_oci_info_encode(&all, &len);

	TEST_ASSERT_NOT_NULL(data);
	TEST_ASSERT_LESS_THAN_INT(sizeof(path), snprintf(path, sizeof(path), "%s/images/sha256-%s", workdir, digits));
	mkdir(path, 0755);
	TEST_ASSERT_LESS_THAN_INT(sizeof(path),
				  snprintf(path, sizeof(path), "%s/images/sha256-%s/info", workdir, digits));

	/* On Zephyr, fopen() does not work for a file */

	const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);

	TEST_ASSERT_GREATER_OR_EQUAL_INT_MESSAGE(0, fd, path);
	TEST_ASSERT_TRUE(write(fd, data, len) == (ssize_t)len);
	TEST_ASSERT_EQUAL_INT(0, close(fd));
	free(data);

	char *complete = ocre_oci_reference_get_name(name, NULL);

	TEST_ASSERT_NOT_NULL(complete);
	snprintf(path, sizeof(path), "%s/images", workdir);
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_names_set(path, complete, bytes));
	free(complete);

	return digest;
}

const char *stored_program(const char *name)
{
	char path[100] = "images/layers/";

	get_digits(name, path + strlen(path));

	return tmp_path(path);
}

void ocre_fixture_tear_down(void)
{
	fail_alloc_stop();
	capture_stop();

	int rc = 0;

#ifndef OCRE_TEST_BOARD_DIRECTORY
	if (old_directory[0]) {
		rc = chdir(old_directory);
		old_directory[0] = '\0';
	}
#endif

	fake_runtime_let_end();
	ocre_deinitialize();

	char wrong[FAKE_STRING + 40] = "";

	for (int i = 0; i < fake.count && !wrong[0]; i++) {
		if (fake.containers[i].destroyed != 1) {
			snprintf(wrong, sizeof(wrong), "%s: destroyed %d times", fake.containers[i].id,
				 fake.containers[i].destroyed);
		}
	}

	/* After a test that failed or was ignored, Unity stops here at the first assertion. So clean up before. */

	fake_runtime_free();
	tmp_dir_remove();

	TEST_ASSERT_EQUAL_INT(0, rc);
	TEST_ASSERT_EQUAL_STRING("", wrong);
	TEST_ASSERT_EQUAL_INT(fake.init_count, fake.deinit_count);
	TEST_ASSERT_NULL_MESSAGE(fake.misuse, fake.misuse);
}

const char *with_reason(const char *text, int error)
{
	static char result[256];

	snprintf(result, sizeof(result), "%s: %s", text, strerror(error));

	return result;
}

struct ocre_container *create_container(const char *id)
{
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", id, true, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);

	return container;
}

struct ocre_container *start_container(const char *id)
{
	struct ocre_container *container = create_container(id);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	ASSERT_STATUS(RUNNING, container);

	return container;
}

void finish_container(struct ocre_container *container, struct fake_container *f)
{
	fake_exit(f, 0);
	ASSERT_EXIT_CODE(0, container);
}

int wait_worker(void *container)
{
	int exit_code = WAIT_NOTHING;

	return ocre_container_wait(container, &exit_code, -1, NULL) ? WAIT_FAILED : exit_code;
}

int start_worker(void *container)
{
	return ocre_container_start(container, NULL);
}
