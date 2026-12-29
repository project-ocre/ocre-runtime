/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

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
	static __thread char digest[OCRE_OCI_DIGEST_TEXT_SIZE + 1];
	char path[512], file[600], digits[65];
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
	snprintf(path, sizeof(path), "%s/images/sha256-%s", workdir, digits);
	mkdir(path, 0755);
	snprintf(file, sizeof(file), "%s/info", path);

	FILE *f = fopen(file, "wb");

	TEST_ASSERT_NOT_NULL(f);
	TEST_ASSERT_EQUAL_size_t(len, fwrite(data, 1, len, f));
	TEST_ASSERT_EQUAL_INT(0, fclose(f));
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

	ocre_deinitialize();

	/* After a test that failed or was ignored, Unity stops here at the first assertion. So clean up before. */

	tmp_dir_remove();

	for (int i = 0; i < fake.count; i++) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(1, fake.containers[i].destroyed, fake.containers[i].id);
	}

	TEST_ASSERT_EQUAL_INT(fake.init_count, fake.deinit_count);
	TEST_ASSERT_NULL_MESSAGE(fake.misuse, fake.misuse);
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
