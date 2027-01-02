/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <unity.h>
#include <ocre/ocre.h>

#include "../signatures/signatures.h"
#include "../unit/common/skipped.h"

void setUp(void)
{
}

void tearDown(void)
{
	/* A test that failed in between leaves the library initialized, and all the next ones would fail too. After the
	 * other ones, this does nothing.
	 */

	ocre_deinitialize();
}

void test_ocre_build_config(void)
{
	TEST_ASSERT_NOT_NULL(ocre_build_configuration.version);
	TEST_ASSERT_NOT_NULL(ocre_build_configuration.commit_id);
	TEST_ASSERT_NOT_NULL(ocre_build_configuration.build_info);
	TEST_ASSERT_NOT_NULL(ocre_build_configuration.build_date);
}

void test_ocre_initialize_null(void)
{
	/* Initialize ocre should work */

	TEST_ASSERT_EQUAL_INT(0, ocre_initialize(NULL));

	ocre_deinitialize();
}

void test_ocre_initialize_arr_null(void)
{
	/* Initialize ocre with a NULL array should work */

	TEST_ASSERT_EQUAL_INT(0, ocre_initialize((const struct ocre_runtime_vtable *const[]){NULL}));

	ocre_deinitialize();
}

static int init_count;
static int deinit_count;

static int dummy_runtime_init_ok(void)
{
	init_count++;

	return 0;
}

static int dummy_runtime_deinit(void)
{
	deinit_count++;

	return 0;
}

const struct ocre_runtime_vtable test_runtime_ok = {
	.runtime_name = "test",
	.init = dummy_runtime_init_ok,
	.deinit = dummy_runtime_deinit,
};

void test_ocre_initialize_vtable_init_ok(void)
{
	/* Initialize ocre with a good vtable should call init on the runtime engine */

	init_count = 0;
	deinit_count = 0;

	TEST_ASSERT_EQUAL_INT(0, ocre_initialize((const struct ocre_runtime_vtable *const[]){
					 &test_runtime_ok,
					 NULL,
				 }));

	TEST_ASSERT_EQUAL_INT(1, init_count);
	TEST_ASSERT_EQUAL_INT(0, deinit_count);

	ocre_deinitialize();

	TEST_ASSERT_EQUAL_INT(1, init_count);
	TEST_ASSERT_EQUAL_INT(1, deinit_count);
}

static int dummy_runtime_init_err(void)
{
	init_count++;

	return -1;
}

const struct ocre_runtime_vtable test_runtime_err = {
	.runtime_name = "test",
	.init = dummy_runtime_init_err,
};

void test_ocre_initialize_vtable_init_err(void)
{
	/* Initialize ocre with a good vtable should call init on the runtime engine but it fails */

	init_count = 0;

	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_initialize((const struct ocre_runtime_vtable *const[]){
					     &test_runtime_err,
					     NULL,
				     }));

	TEST_ASSERT_EQUAL_INT(1, init_count);
}

void test_ocre_initialize_duplicate(void)
{
	/* Try to initialize ocre with two runtime engines with the same name should fail */

	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_initialize((const struct ocre_runtime_vtable *const[]){
					     &test_runtime_ok,
					     &test_runtime_ok,
					     NULL,
				     }));
}

const struct ocre_runtime_vtable dummy_runtime = {
	.runtime_name = "dummy",
	.init = dummy_runtime_init_ok,
	.deinit = dummy_runtime_deinit,
};

void test_ocre_initialize_init_called(void)
{
	/* Initialize ocre with two different runtime engines should call init on both */

	init_count = 0;
	deinit_count = 0;

	TEST_ASSERT_EQUAL_INT(0, ocre_initialize((const struct ocre_runtime_vtable *const[]){
					 &test_runtime_ok,
					 &dummy_runtime,
					 NULL,
				 }));

	TEST_ASSERT_EQUAL_INT(2, init_count);

	ocre_deinitialize();

	TEST_ASSERT_EQUAL_INT(2, deinit_count);
}

/* A runtime engine with containers that run until they are killed, and that can be paused */

#define FAKE_EXIT_STATUS 3

static sem_t fake_stop;

#ifndef __ZEPHYR__
static pthread_t fake_starter;
static int fake_signal;
#endif

static void *fake_create(const struct ocre_runtime_create_args *args)
{
	return &fake_stop;
}

static int fake_destroy(void *runtime_context)
{
	return 0;
}

static int fake_thread_execute(void *runtime_context, int stdin_fd, sem_t *start_sem)
{
#ifndef __ZEPHYR__
	if (fake_signal) {
		/* Interrupt whoever is waiting for the container to start */

		usleep(100000);
		pthread_kill(fake_starter, fake_signal);
		usleep(100000);
	}
#endif

	sem_post(start_sem);

	while (sem_wait(&fake_stop) && errno == EINTR) {
	}

	return FAKE_EXIT_STATUS;
}

static int fake_kill(void *runtime_context)
{
	return sem_post(&fake_stop);
}

static int fake_pause(void *runtime_context)
{
	return 0;
}

static const struct ocre_runtime_vtable fake_runtime = {
	.runtime_name = "fake",
	.create = fake_create,
	.destroy = fake_destroy,
	.thread_execute = fake_thread_execute,
	.kill = fake_kill,
	.pause = fake_pause,
	.unpause = fake_pause,
};

static struct ocre_context *fake_context;

static struct ocre_container *fake_setup(void)
{
	TEST_ASSERT_EQUAL_INT(0, sem_init(&fake_stop, 0, 0));
	TEST_ASSERT_EQUAL_INT(0, ocre_initialize((const struct ocre_runtime_vtable *const[]){&fake_runtime, NULL}));

	fake_context = ocre_create_context(NULL, NULL);
	TEST_ASSERT_NOT_NULL(fake_context);

	struct ocre_container *container = ocre_context_create_container(
		fake_context, "return0", "id", true, &(const struct ocre_container_args){.runtime = "fake"}, NULL);
	TEST_ASSERT_NOT_NULL(container);

	return container;
}

static void fake_teardown(void)
{
	const int rc = ocre_destroy_context(fake_context);

	ocre_deinitialize();
	sem_destroy(&fake_stop);
	fake_context = NULL;

	TEST_ASSERT_EQUAL_INT(0, rc);
}

#ifndef __ZEPHYR__

static void fake_signal_handler(int sig)
{
}

void test_ocre_container_start_interrupted(void)
{
	struct ocre_container *container = fake_setup();

	/* No SA_RESTART, so blocking functions fail with EINTR */

	const struct sigaction action = {.sa_handler = fake_signal_handler};
	TEST_ASSERT_EQUAL_INT(0, sigaction(SIGUSR2, &action, NULL));

	fake_starter = pthread_self();
	fake_signal = SIGUSR2;
	int rc = ocre_container_start(container, NULL);
	fake_signal = 0;

	TEST_ASSERT_EQUAL_INT(0, rc);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));

	fake_teardown();
}

#else
/* It has no pthread_kill(), and its sigaction() fails with ENOSYS */
SKIPPED_TEST(test_ocre_container_start_interrupted, "Zephyr has no signals, so nothing can interrupt the wait")
#endif

static void *fake_wait(void *arg)
{
	/* A negative number in case it fails, or if there is no exit status */

	int status = -1;

	if (ocre_container_wait(arg, &status, -1, NULL)) {
		status = -2;
	}

	return (void *)(intptr_t)status;
}

void test_ocre_container_wait_paused(void)
{
	pthread_t waiter;
	void *status;
	struct ocre_container *container = fake_setup();

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_pause(container, NULL));

	/* It should wait until the container is unpaused and exits */

	TEST_ASSERT_EQUAL_INT(0, pthread_create(&waiter, NULL, fake_wait, container));
	usleep(100000);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_unpause(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));

	TEST_ASSERT_EQUAL_INT(0, pthread_join(waiter, &status));
	TEST_ASSERT_EQUAL_INT(FAKE_EXIT_STATUS, (int)(intptr_t)status);

	fake_teardown();
}

void test_ocre_container_wait_restarted(void)
{
	pthread_t waiters[4];
	struct ocre_container *container = fake_setup();

	/* All of them should get an exit status, even if somebody starts the container again right after it exits */

	for (int i = 0; i < 100; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

		for (int j = 0; j < 4; j++) {
			TEST_ASSERT_EQUAL_INT(0, pthread_create(&waiters[j], NULL, fake_wait, container));
		}

		usleep(1000);
		TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));

		/* Where the threads do not run at the same time, the container needs this to end */

		while (ocre_container_get_status(container) != OCRE_CONTAINER_STATUS_STOPPED) {
			usleep(1000);
		}

		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

		usleep(1000);
		TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));

		for (int j = 0; j < 4; j++) {
			void *status;
			TEST_ASSERT_EQUAL_INT(0, pthread_join(waiters[j], &status));
			TEST_ASSERT_EQUAL_INT(FAKE_EXIT_STATUS, (int)(intptr_t)status);
		}

		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
	}

	fake_teardown();
}

void test_ocre_context_destroy_paused(void)
{
	struct ocre_container *container = fake_setup();

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_pause(container, NULL));

	/* The container should be terminated, and nobody should use the context after this */

	fake_teardown();
}

void test_ocre_container_set_input_detached(void)
{
	struct ocre_container *container = fake_setup();

	/* Its input is for who attaches to it. This is only possible for the other containers, and only on NuttX. */

	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_set_input(NULL, STDIN_FILENO));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_set_input(container, STDIN_FILENO));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_set_input(container, STDIN_FILENO));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_set_input(container, -1));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));

	fake_teardown();
}

static int fake_deinit_count;

static int fake_deinit(void)
{
	fake_deinit_count++;

	return 0;
}

void test_ocre_initialize_vtable_init_err_no_deinit(void)
{
	/* Only the runtime engines that were initialized should be deinitialized: not the one that fails or the ones
	 * after it
	 */

	const struct ocre_runtime_vtable first = {
		.runtime_name = "first",
		.init = dummy_runtime_init_ok,
		.deinit = fake_deinit,
	};
	const struct ocre_runtime_vtable failing = {
		.runtime_name = "failing",
		.init = dummy_runtime_init_err,
		.deinit = fake_deinit,
	};
	const struct ocre_runtime_vtable last = {
		.runtime_name = "last",
		.init = dummy_runtime_init_ok,
		.deinit = fake_deinit,
	};

	fake_deinit_count = 0;
	TEST_ASSERT_NOT_EQUAL_INT(
		0, ocre_initialize((const struct ocre_runtime_vtable *const[]){&first, &failing, &last, NULL}));
	TEST_ASSERT_EQUAL_INT(1, fake_deinit_count);
}

extern const struct ocre_runtime_vtable ocre_wamr_vtable;

/* A runtime engine that uses the built-in one, and only knows the program */
static void *create_with_image(const struct ocre_runtime_create_args *args)
{
	return ocre_wamr_vtable.create(&(const struct ocre_runtime_create_args){
		.img_path = args->img_path,
		.img_offset = args->img_offset,
		.img_size = args->img_size,
	});
}

void test_runtime_engine_defaults(void)
{
	const struct ocre_runtime_vtable runtime = {
		.runtime_name = "image",
		.create = create_with_image,
		.destroy = ocre_wamr_vtable.destroy,
		.thread_execute = ocre_wamr_vtable.thread_execute,
		.kill = ocre_wamr_vtable.kill,
	};
	const struct ocre_container_args args = {
		.runtime = "image",
		.argv = (const char *[]){"Zirigdum", NULL},
	};
	int status = -1;

	TEST_ASSERT_EQUAL_INT(0, ocre_initialize((const struct ocre_runtime_vtable *const[]){&runtime, NULL}));

	struct ocre_context *context = ocre_create_context(NULL, NULL);
	struct ocre_container *container =
		ocre_context_create_container(context, "print_args", NULL, true, &args, NULL);

#ifndef __ZEPHYR__
	/* It writes to the output of this program, so this is a socket while it runs. Zephyr has no dup2(). */

	static char output[4096];
	int stdout_pair[2];

	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, stdout_pair));
	fflush(stdout);

	const int saved = dup(STDOUT_FILENO);

	dup2(stdout_pair[1], STDOUT_FILENO);
#endif

	const int rc = ocre_container_start(container, NULL) || ocre_container_wait(container, &status, -1, NULL);

#ifndef __ZEPHYR__
	fflush(stdout);
	dup2(saved, STDOUT_FILENO);
	close(saved);
	close(stdout_pair[1]);
#endif

	/* The runtime engine must be valid until here */

	ocre_deinitialize();

	TEST_ASSERT_EQUAL_INT(0, rc);
	TEST_ASSERT_EQUAL_INT(0, status);

#ifndef __ZEPHYR__
	TEST_ASSERT_GREATER_THAN_INT(0, read(stdout_pair[0], output, sizeof(output) - 1));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(output, "argv[0]="), output);
	TEST_ASSERT_NULL(strstr(output, "Zirigdum"));

	close(stdout_pair[0]);
#endif
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_ocre_build_config);
	RUN_TEST(test_ocre_initialize_null);
	RUN_TEST(test_ocre_initialize_arr_null);
	RUN_TEST(test_ocre_initialize_vtable_init_ok);
	RUN_TEST(test_ocre_initialize_vtable_init_err);
	RUN_TEST(test_ocre_initialize_duplicate);
	RUN_TEST(test_ocre_initialize_init_called);
	RUN_TEST(test_ocre_container_start_interrupted);
	RUN_TEST(test_ocre_container_wait_restarted);
	RUN_TEST(test_runtime_engine_defaults);
	RUN_TEST(test_ocre_container_wait_paused);
	RUN_TEST(test_ocre_context_destroy_paused);
	RUN_TEST(test_ocre_container_set_input_detached);
	RUN_TEST(test_ocre_initialize_vtable_init_err_no_deinit);
	run_signature_tests();
	return UNITY_END();
}
