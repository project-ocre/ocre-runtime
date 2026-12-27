/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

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
