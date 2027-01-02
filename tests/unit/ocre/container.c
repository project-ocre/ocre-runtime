/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Life cycle of a container, as defined in <ocre/container.h> and docs/how-it-works/Design.md */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <sys/wait.h>

#include <unistd.h>

#include "capture.h"
#include "make_pipe.h"
#include "ocre_fixture.h"
#include "skipped.h"
#include "thread_value.h"

int __real_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*func)(void *), void *arg);
int __real_pthread_join(pthread_t thread, void **result);
int __real_pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex);

static atomic_bool pthread_create_fails = false;
static int threads = 0;		     /**< Created and not joined yet */
static atomic_size_t stack_size = 0; /**< Of the last thread that was created with attributes */
static thread_value spurious_wakeups;

int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*func)(void *), void *arg)
{
	if (pthread_create_fails) {
		return EAGAIN;
	}

	__atomic_add_fetch(&threads, 1, __ATOMIC_SEQ_CST);

	if (attr) {
		size_t size = 0;

		pthread_attr_getstacksize(attr, &size);
		stack_size = size;
	}

	const int rc = __real_pthread_create(thread, attr, func, arg);

	/* On a small board, there is not always enough memory for another one */

	if (rc) {
		__atomic_sub_fetch(&threads, 1, __ATOMIC_SEQ_CST);
	}

	return rc;
}

int __wrap_pthread_join(pthread_t thread, void **result)
{
	__atomic_sub_fetch(&threads, 1, __ATOMIC_SEQ_CST);

	return __real_pthread_join(thread, result);
}

int __real_pthread_mutex_unlock(pthread_mutex_t *mutex);

/* A thread that waits only gets the mutex back when this is posted */
static sem_t wake_up;
static thread_value late;

int __wrap_pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex)
{
	/* POSIX allows it to return at any time */

	if (thread_value_get(&spurious_wakeups)) {
		thread_value_set(&spurious_wakeups, 0);
		return 0;
	}

	const int rc = __real_pthread_cond_wait(cond, mutex);

	if (thread_value_get(&late)) {
		thread_value_set(&late, 0);
		__real_pthread_mutex_unlock(mutex);
		sem_wait(&wake_up);
		pthread_mutex_lock(mutex);
	}

	return rc;
}

/* The others get the time to do something each time that this thread unlocks a mutex */
static thread_value slow_unlock;

int __wrap_pthread_mutex_unlock(pthread_mutex_t *mutex)
{
	int rc = __real_pthread_mutex_unlock(mutex);

	if (thread_value_get(&slow_unlock)) {
		usleep(20000);
	}

	return rc;
}

void setUp(void)
{
	pthread_create_fails = false;
	threads = 0;
	stack_size = 0;
	ocre_fixture_set_up();
}

void tearDown(void)
{
	pthread_create_fails = false;
	ocre_fixture_tear_down();

	/* The stack of a thread is only released after somebody joins it */

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, threads, "Threads were leaked");
}

/* Create a detached container on the runtime engine that does not support stop, pause and unpause */
static struct ocre_container *start_minimal_container(void)
{
	struct ocre_container *container = ocre_context_create_container(
		context, "image.wasm", "c", true, &(const struct ocre_container_args){.runtime = "fake/minimal"}, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	return container;
}

static struct ocre_container *create_foreground_container(void)
{
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", "c", false, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);

	return container;
}

/* Start */

static void test_created_container_does_not_run(void)
{
	struct ocre_container *container = create_container("c");

	ASSERT_STATUS(CREATED, container);
	TEST_ASSERT_EQUAL_INT(0, fake_last()->executed);
}

static void test_start_detached(void)
{
	struct ocre_container *container = create_container("c");

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	ASSERT_STATUS(RUNNING, container);
	TEST_ASSERT_EQUAL_INT(1, fake_last()->executed);

	fake_exit(fake_last(), 3);
	ASSERT_EXIT_CODE(3, container);
	ASSERT_STATUS(EXITED, container);
	TEST_ASSERT_EQUAL_INT(1, fake_last()->executed);
}

#ifndef __ZEPHYR__
/* The runtime engine uses all of the stack, so the default of the system would be a waste */
static void test_start_limits_the_stack(void)
{
	struct ocre_container *container = start_container("c");

#ifdef OCRE_TEST_BOARD_DIRECTORY
	TEST_ASSERT_EQUAL_UINT64(CONFIG_OCRE_CONTAINER_STACK_SIZE, stack_size);
#else
	TEST_ASSERT_EQUAL_UINT64(256 * 1024 + 4 * sysconf(_SC_PAGESIZE), stack_size);
#endif

	finish_container(container, fake_last());
}
#else
SKIPPED_TEST(test_start_limits_the_stack, "There, one option has the size of all the stacks")
#endif

static void test_start_foreground_returns_after_exit(void)
{
	struct ocre_container *container = create_foreground_container();
	struct worker start;

	worker_start(&start, start_worker, container);
	fake_wait_executing(fake_last(), 1);
	TEST_ASSERT_TRUE(worker_wait_blocked(&start));

	fake_exit(fake_last(), 7);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&start));

	ASSERT_STATUS(EXITED, container);
	ASSERT_EXIT_CODE(7, container);
}

static void test_start_foreground_that_exits_at_once(void)
{
	struct ocre_container *container = create_foreground_container();

	fake.exit_at_once = true;
	fake.exit_code = 9;

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	ASSERT_STATUS(EXITED, container);
	ASSERT_EXIT_CODE(9, container);
}

/* The semaphore in thread_execute() tells when the container is ready to be killed */
static void test_start_returns_only_when_ready(void)
{
	struct ocre_container *container = create_container("c");
	struct worker start;

	fake.never_ready = true;

	worker_start(&start, start_worker, container);
	fake_wait_executing(fake_last(), 1);
	bool blocked = worker_wait_blocked(&start);

	fake_set_ready();
	TEST_ASSERT_EQUAL_INT(0, worker_join(&start));
	TEST_ASSERT_TRUE(blocked);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
}

static void test_start_again(void)
{
	struct ocre_container *container = create_container("c");

	for (int i = 1; i <= 3; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		ASSERT_STATUS(RUNNING, container);
		TEST_ASSERT_EQUAL_INT(i, fake_last()->executed);

		fake_exit(fake_last(), 10 + i);
		ASSERT_EXIT_CODE(10 + i, container);
		ASSERT_STATUS(EXITED, container);
	}

	/* It is still the same instance */

	TEST_ASSERT_EQUAL_INT(1, fake.count);
}

static void test_start_again_without_wait(void)
{
	struct ocre_container *container = create_container("c");

	fake.exit_at_once = true;

	for (int i = 1; i <= 20; i++) {
		fake.exit_code = i;

		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

		while (ocre_container_get_status(container) == OCRE_CONTAINER_STATUS_RUNNING) {
			usleep(1000);
		}
	}

	TEST_ASSERT_EQUAL_INT(20, fake_last()->executed);
	ASSERT_EXIT_CODE(20, container);
}

static void test_start_running_fails(void)
{
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	int result = ocre_container_start(container, NULL);
	int executed = f->executed;

	ASSERT_STATUS(RUNNING, container);

	fake_exit(f, 0);
	while (ocre_container_get_status(container) != OCRE_CONTAINER_STATUS_EXITED) {
		usleep(1000);
	}

	TEST_ASSERT_NOT_EQUAL(0, result);
	TEST_ASSERT_EQUAL_INT(1, executed);
}

static void test_start_without_threads_fails(void)
{
	struct ocre_container *container = create_container("c");

	pthread_create_fails = true;
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_start(container, NULL));
	pthread_create_fails = false;

	/* There can be memory for it later, for example after another container has ended */

	ASSERT_STATUS(CREATED, container);
	TEST_ASSERT_EQUAL_INT(0, fake_last()->executed);
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_wait(container, NULL, -1, NULL));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	fake_exit(fake_last(), 5);
	ASSERT_EXIT_CODE(5, container);

	/* It also keeps what it had if this happens after it has run */

	pthread_create_fails = true;
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_start(container, NULL));
	pthread_create_fails = false;

	ASSERT_STATUS(EXITED, container);
	ASSERT_EXIT_CODE(5, container);
	TEST_ASSERT_EQUAL_INT(1, fake_last()->executed);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

/* Nobody has asked for the status of the first one. On a device, the second one can need the memory of its stack. */
static void test_start_after_another_has_ended(void)
{
	struct ocre_container *second = create_container("second");
	struct ocre_container *first = start_container("first");
	struct fake_container *first_fake = fake_last();
	struct ocre_container *running = start_container("running");
	struct fake_container *running_fake = fake_last();

	fake_exit(first_fake, 0);

	/* Its thread can take some time to end */

	for (int i = 0; threads > 1 && i < 1000; i++) {
		usleep(1000);
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(second, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_kill_and_wait(second, -1, NULL));
	}

	TEST_ASSERT_EQUAL_INT(1, threads);
	ASSERT_STATUS(EXITED, first);
	ASSERT_STATUS(RUNNING, running);
	finish_container(running, running_fake);
}

/* Automatic removal */

static struct ocre_container *create_auto_remove(void)
{
	const char *capabilities[] = {"filesystem", NULL};
	const struct ocre_container_args args = {.capabilities = capabilities, .auto_remove = true};

	struct ocre_container *container =
		ocre_context_create_container(context, "image.wasm", "c", false, &args, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_TRUE(tmp_exists("containers/c"));

	return container;
}

static void assert_removed(void)
{
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, "c", NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
	TEST_ASSERT_EQUAL_INT(1, fake_last()->destroyed);
	TEST_ASSERT_FALSE(tmp_exists("containers/c"));
}

static void test_auto_remove(void)
{
	struct ocre_container *container = create_auto_remove();
	struct worker start;

	worker_start(&start, start_worker, container);
	fake_wait_executing(fake_last(), 1);
	TEST_ASSERT_TRUE(worker_wait_blocked(&start));
	TEST_ASSERT_EQUAL_PTR(container, ocre_context_get_container_by_id(context, "c", NULL));

	fake_exit(fake_last(), 7);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&start));
	assert_removed();

	/* The ID can be used again */

	create_container("c");
}

/* Who is already waiting still gets the exit code */
static void test_auto_remove_with_waiters(void)
{
	struct ocre_container *container = create_auto_remove();
	struct worker start;
	struct worker workers[4];

	worker_start(&start, start_worker, container);
	fake_wait_executing(fake_last(), 1);
	TEST_ASSERT_TRUE(worker_wait_blocked(&start));

	for (int i = 0; i < 4; i++) {
		worker_start(&workers[i], wait_worker, container);
	}

	for (int i = 0; i < 4; i++) {
		TEST_ASSERT_TRUE(worker_wait_blocked(&workers[i]));
	}

	fake_exit(fake_last(), 21);

	for (int i = 0; i < 4; i++) {
		TEST_ASSERT_EQUAL_INT(21, worker_join(&workers[i]));
	}

	TEST_ASSERT_EQUAL_INT(0, worker_join(&start));
	assert_removed();
}

/* Nobody else would remove it if it does not start */
static void test_auto_remove_start_failure(void)
{
	struct ocre_container *container = create_auto_remove();

	pthread_create_fails = true;
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_start(container, NULL));
	pthread_create_fails = false;

	assert_removed();
}

/* A detached container removes itself */

static struct ocre_container *create_detached_auto_remove(struct ocre_context *in)
{
	const char *capabilities[] = {"filesystem", NULL};
	const struct ocre_container_args args = {.capabilities = capabilities, .auto_remove = true};

	struct ocre_container *container = ocre_context_create_container(in, "image.wasm", "c", true, &args, NULL);
	TEST_ASSERT_NOT_NULL(container);

	return container;
}

static void wait_until_removed(void)
{
	while (ocre_context_get_container_count(context)) {
		usleep(1000);
	}
}

static void test_auto_remove_detached(void)
{
	struct ocre_container *container = create_detached_auto_remove(context);

	TEST_ASSERT_TRUE(tmp_exists("containers/c"));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	ASSERT_STATUS(RUNNING, container);
	TEST_ASSERT_EQUAL_PTR(container, ocre_context_get_container_by_id(context, "c", NULL));

	fake_exit(fake_last(), 7);
	wait_until_removed();
	assert_removed();

	/* Without holding it, nobody can use the pointer now */

	TEST_ASSERT_NOT_EQUAL(0, ocre_context_hold_container(context, container));
	TEST_ASSERT_NOT_EQUAL(0, ocre_context_remove_container(context, container, NULL));
}

/* When they get the exit code, the ID can already be used again */
static void test_auto_remove_detached_with_waiters(void)
{
	for (int i = 0; i < CONTAINER_ROUNDS(50); i++) {
		struct worker workers[4];
		struct ocre_container *container = create_detached_auto_remove(context);

		TEST_ASSERT_EQUAL_INT(0, ocre_context_hold_container(context, container));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

		for (int j = 0; j < 4; j++) {
			worker_start(&workers[j], wait_worker, container);
		}

		for (int j = 0; j < 4; j++) {
			TEST_ASSERT_TRUE(worker_wait_blocked(&workers[j]));
		}

		fake_exit(fake_last(), 21);

		for (int j = 0; j < 4; j++) {
			TEST_ASSERT_EQUAL_INT(21, worker_join(&workers[j]));
			TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, "c", NULL));
		}

		assert_removed();
		ocre_container_release(container);
	}
}

/* It can be gone before ocre_container_start() returns */
static void test_auto_remove_detached_that_exits_at_once(void)
{
	fake.exit_at_once = true;

	for (int i = 0; i < CONTAINER_ROUNDS(100); i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(create_detached_auto_remove(context), NULL));
		wait_until_removed();
	}

	struct ocre_container *container = create_detached_auto_remove(context);

	thread_value_set(&slow_unlock, 1);
	int rc = ocre_container_start(container, NULL);
	thread_value_set(&slow_unlock, 0);

	TEST_ASSERT_EQUAL_INT(0, rc);
	wait_until_removed();
}

static void test_auto_remove_detached_start_failure(void)
{
	struct ocre_container *container = create_detached_auto_remove(context);

	pthread_create_fails = true;
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_start(container, NULL));
	pthread_create_fails = false;

	assert_removed();
}

/* It is running until it is gone, so nobody else can start or remove it */
static void test_auto_remove_detached_twice(void)
{
	struct ocre_container *container = create_detached_auto_remove(context);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_start(container, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_context_remove_container(context, container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	wait_until_removed();
	assert_removed();
}

/* The container can be about to remove itself. Either it does, or the context does. */
static void test_auto_remove_detached_while_destroying(void)
{
	for (int i = 0; i < CONTAINER_ROUNDS(200); i++) {
		struct ocre_context *other = ocre_create_context(tmp_path("other"), NULL);
		TEST_ASSERT_NOT_NULL(other);
		store_image(ocre_context_get_working_directory(other), "image.wasm", NULL);

		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(create_detached_auto_remove(other), NULL));

		if (i % 2) {
			fake_exit(fake_last(), 0);
		}

		TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(other));
		TEST_ASSERT_EQUAL_INT(1, fake_last()->destroyed);
	}
}

/* A container that is held can be used after its context is gone */
static void test_auto_remove_start_without_context(void)
{
	for (int detached = 0; detached < 2; detached++) {
		const struct ocre_container_args args = {.auto_remove = true};
		struct ocre_context *other = ocre_create_context(tmp_path("other"), NULL);
		TEST_ASSERT_NOT_NULL(other);
		store_image(ocre_context_get_working_directory(other), "image.wasm", NULL);

		struct ocre_container *container =
			ocre_context_create_container(other, "image.wasm", "c", detached, &args, NULL);
		TEST_ASSERT_NOT_NULL(container);
		TEST_ASSERT_EQUAL_INT(0, ocre_context_hold_container(other, container));

		fake.exit_at_once = true;
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(other));

		ASSERT_STATUS(UNKNOWN, container);
		TEST_ASSERT_NOT_EQUAL(0, ocre_container_start(container, NULL));
		ocre_container_release(container);
	}
}

/* Who waits for the container does not use the context after that, because it can already be gone */
static void test_auto_remove_while_destroying(void)
{
	const struct ocre_container_args args = {.auto_remove = true};

	for (int i = 0; i < CONTAINER_ROUNDS(200); i++) {
		struct worker start;
		struct ocre_context *other = ocre_create_context(tmp_path("other"), NULL);
		TEST_ASSERT_NOT_NULL(other);
		store_image(ocre_context_get_working_directory(other), "image.wasm", NULL);

		struct ocre_container *container =
			ocre_context_create_container(other, "image.wasm", "c", false, &args, NULL);
		TEST_ASSERT_NOT_NULL(container);

		worker_start(&start, start_worker, container);
		fake_wait_executing(fake_last(), 1);

		TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(other));
		TEST_ASSERT_EQUAL_INT(0, worker_join(&start));
		TEST_ASSERT_EQUAL_INT(1, fake_last()->destroyed);
	}
}

/* Hold */

static void test_hold(void)
{
	struct ocre_container *container = start_container("c");

	TEST_ASSERT_EQUAL_INT(0, ocre_context_hold_container(context, container));
	finish_container(container, fake_last());

	/* This does not prevent the container from being removed */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	TEST_ASSERT_EQUAL_INT(1, fake_last()->destroyed);
	TEST_ASSERT_NOT_EQUAL(0, ocre_context_hold_container(context, container));

	/* Another one with the same ID is not this one */

	struct ocre_container *other = create_container("c");

	TEST_ASSERT_TRUE(other != container);
	TEST_ASSERT_EQUAL_STRING("c", ocre_container_get_id(container));
	TEST_ASSERT_EQUAL_STRING("image.wasm", ocre_container_get_image(container));
	ASSERT_STATUS(UNKNOWN, container);
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_start(container, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_stop(container, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_pause(container, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_unpause(container, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_wait(container, NULL, -1, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_context_remove_container(context, container, NULL));
	ocre_container_release(container);

	ASSERT_STATUS(CREATED, other);
}

static void test_hold_invalid(void)
{
	struct ocre_container *container = create_container("c");

	TEST_ASSERT_NOT_EQUAL(0, ocre_context_hold_container(NULL, container));
	TEST_ASSERT_NOT_EQUAL(0, ocre_context_hold_container(context, NULL));
	ocre_container_release(NULL);
}

/* As several shells do: all of them use the same few IDs, and some of the containers remove themselves */

#ifdef OCRE_TEST_BOARD_DIRECTORY
#define STRESS_THREADS 4
#define STRESS_ROUNDS  (FAKE_CONTAINERS / STRESS_THREADS)
#else
#define STRESS_THREADS 6
#define STRESS_ROUNDS  40
#endif

static struct ocre_container *find_and_hold(const char *id)
{
	struct ocre_container *container = ocre_context_get_container_by_id(context, id, NULL);

	return container && !ocre_context_hold_container(context, container) ? container : NULL;
}

static void check_info(void *arg, const struct ocre_container_info *info)
{
	bool *valid = arg;

	if (strlen(info->id) != 1 || strcmp(info->image, "image.wasm") || !info->detached) {
		*valid = false;
	}
}

static int stress_worker(void *arg)
{
	unsigned int seed = (uintptr_t)arg;

	for (int i = 0; i < STRESS_ROUNDS; i++) {
		const char id[] = {'a' + rand_r(&seed) % 3, '\0'};
		const int kind = rand_r(&seed) % 3;
		const struct ocre_container_args args = {
			.restart = kind == 1 ? "always" : "no",
			.auto_remove = kind == 0,
		};
		struct ocre_container *container =
			ocre_context_create_container(context, "image.wasm", id, true, &args, NULL);
		if (container && !ocre_context_hold_container(context, container)) {
			ocre_container_start(container, NULL);
			ocre_container_release(container);
		}

		container = find_and_hold(id);
		if (container) {
			switch (rand_r(&seed) % 4) {
				case 0:
					ocre_container_start(container, NULL);
					break;
				case 1:
					ocre_container_pause(container, NULL);
					break;
				case 2:
					ocre_container_stop(container, NULL);
					break;
				default:
					break;
			}

			ocre_container_kill(container, NULL);

			if (rand_r(&seed) % 2) {
				ocre_container_wait(container, NULL, -1, NULL);
			}

			ocre_context_remove_container(context, container, NULL);
			ocre_container_release(container);
		}

		bool valid = true;

		if (ocre_context_get_containers(context, NULL, check_info, &valid, NULL) || !valid) {
			return -1;
		}
	}

	return 0;
}

static void test_stress(void)
{
	struct worker workers[STRESS_THREADS];

	for (int i = 0; i < STRESS_THREADS; i++) {
		worker_start(&workers[i], stress_worker, (void *)(uintptr_t)(i + 1));
	}

	for (int i = 0; i < STRESS_THREADS; i++) {
		TEST_ASSERT_EQUAL_INT(0, worker_join(&workers[i]));
	}
}

/* Wait */

/* The same status has to mean the same for us and for the system */
static void test_exit_status_is_the_same_as_posix(void)
{
	for (int code = 0; code <= 255; code++) {
		int status = OCRE_W_EXITCODE(code, 0);

		TEST_ASSERT_TRUE(OCRE_WIFEXITED(status));
		TEST_ASSERT_FALSE(OCRE_WIFSIGNALED(status));
		TEST_ASSERT_EQUAL_INT(code, OCRE_WEXITSTATUS(status));

		TEST_ASSERT_TRUE(WIFEXITED(status));
		TEST_ASSERT_FALSE(WIFSIGNALED(status));
		TEST_ASSERT_EQUAL_INT(code, WEXITSTATUS(status));
	}

	static const int signals[][2] = {{OCRE_SIGNAL_ABORT, SIGABRT}, {OCRE_SIGNAL_KILL, SIGKILL}};

	for (size_t i = 0; i < sizeof(signals) / sizeof(signals[0]); i++) {
		int status = OCRE_W_EXITCODE(0, signals[i][0]);

		TEST_ASSERT_TRUE(OCRE_WIFSIGNALED(status));
		TEST_ASSERT_FALSE(OCRE_WIFEXITED(status));
		TEST_ASSERT_EQUAL_INT(signals[i][1], OCRE_WTERMSIG(status));

		TEST_ASSERT_TRUE(WIFSIGNALED(status));
		TEST_ASSERT_FALSE(WIFEXITED(status));
		TEST_ASSERT_EQUAL_INT(signals[i][1], WTERMSIG(status));
	}

	/* The other bits of the exit code are lost, and never become a signal */

	TEST_ASSERT_EQUAL_INT(0, OCRE_W_EXITCODE(0, 0));
	TEST_ASSERT_EQUAL_INT(255, OCRE_WEXITSTATUS(OCRE_W_EXITCODE(-1, 0)));
	TEST_ASSERT_TRUE(OCRE_WIFEXITED(OCRE_W_EXITCODE(-1, 0)));
	TEST_ASSERT_EQUAL_INT(1, OCRE_WEXITSTATUS(OCRE_W_EXITCODE(257, 0)));
}

static void test_wait_exit_codes(void)
{
	static const int codes[] = {0, 1, 42, 255, -1};

	struct ocre_container *container = create_container("c");

	for (size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		fake_exit(fake_last(), codes[i]);
		ASSERT_EXIT_CODE(codes[i], container);
	}
}

static void test_wait_again_returns_the_same(void)
{
	struct ocre_container *container = start_container("c");

	fake_exit(fake_last(), 5);
	ASSERT_EXIT_CODE(5, container);
	ASSERT_EXIT_CODE(5, container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
}

static void test_wait_before_start_fails(void)
{
	struct ocre_container *container = create_container("c");

	TEST_ASSERT_NOT_EQUAL(0, ocre_container_wait(container, NULL, -1, NULL));
	ASSERT_STATUS(CREATED, container);
}

/* Each one needs a stack */
#ifdef OCRE_TEST_BOARD_DIRECTORY
#define MANY 4
#else
#define MANY 8
#endif

static void test_wait_many(void)
{
	struct ocre_container *container = start_container("c");
	struct worker workers[MANY];

	for (int i = 0; i < MANY; i++) {
		worker_start(&workers[i], wait_worker, container);
	}

	for (int i = 0; i < MANY; i++) {
		TEST_ASSERT_TRUE(worker_wait_blocked(&workers[i]));
	}

	fake_exit(fake_last(), 21);

	for (int i = 0; i < MANY; i++) {
		TEST_ASSERT_EQUAL_INT(21, worker_join(&workers[i]));
	}

	ASSERT_STATUS(EXITED, container);
}

static int late_wait_worker(void *container)
{
	thread_value_set(&late, 1);

	return wait_worker(container);
}

/* All of them should get the exit code of their run, even if the container already runs again when they continue */
static void test_wait_many_and_start_again(void)
{
	struct ocre_container *container = create_container("c");

	TEST_ASSERT_EQUAL_INT(0, sem_init(&wake_up, 0, 0));

	for (int i = 0; i < 20; i++) {
		struct worker workers[4];

		fake.exit_code = 3;
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

		for (int j = 0; j < 4; j++) {
			worker_start(&workers[j], i % 2 ? late_wait_worker : wait_worker, container);
		}

		for (int j = 0; j < 4; j++) {
			TEST_ASSERT_TRUE(worker_wait_blocked(&workers[j]));
		}

		TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));

		while (ocre_container_get_status(container) != OCRE_CONTAINER_STATUS_STOPPED) {
			usleep(1000);
		}

		/* The next run ends in another way. It has ended before the late ones look. */

		fake.exit_code = 4;
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
		ASSERT_EXIT_CODE(4, container);

		for (int j = 0; j < 4 && i % 2; j++) {
			sem_post(&wake_up);
		}

		for (int j = 0; j < 4; j++) {
			TEST_ASSERT_EQUAL_INT(3, worker_join(&workers[j]));
		}
	}

	sem_destroy(&wake_up);
}

static int spurious_wait_worker(void *container)
{
	thread_value_set(&spurious_wakeups, 1);

	return wait_worker(container);
}

static void test_wait_ignores_spurious_wakeups(void)
{
	struct ocre_container *container = start_container("c");
	struct worker wait;

	worker_start(&wait, spurious_wait_worker, container);
	worker_wait_blocked(&wait);

	fake_exit(fake_last(), 6);
	int result = worker_join(&wait);
	ASSERT_EXIT_CODE(6, container);

	TEST_ASSERT_EQUAL_INT(6, result);
}

/* Cancel a wait */

struct cancelled {
	struct ocre_container *container;
	bool start;
	int cancel_fd;
	int status;
};

#define NO_STATUS 12345

static int cancelled_worker(void *arg)
{
	struct cancelled *c = arg;

	c->status = NO_STATUS;

	return c->start ? ocre_container_start_and_wait(c->container, &c->status, c->cancel_fd, NULL)
			: ocre_container_wait(c->container, &c->status, c->cancel_fd, NULL);
}

static void open_cancel(int ends[2])
{
	make_short_pipe(ends);
	TEST_ASSERT_EQUAL_INT(0, fcntl(ends[0], F_SETFL, O_NONBLOCK));
}

/* A container that runs, or that is started by the wait */
static void prepare(struct cancelled *c, bool start, int cancel_fd)
{
	*c = (struct cancelled){
		.container = start ? create_foreground_container() : start_container("c"),
		.start = start,
		.cancel_fd = cancel_fd,
	};
}

/* Nothing has happened to the container, and everybody can still wait for it */
static void assert_goes_on(struct cancelled *c, struct worker *other)
{
	struct fake_container *f = fake_last();

	TEST_ASSERT_EQUAL_INT(NO_STATUS, c->status);
	ASSERT_STATUS(RUNNING, c->container);
	TEST_ASSERT_EQUAL_INT(1, f->executed);
	TEST_ASSERT_EQUAL_INT(0, f->stopped + f->killed);

	fake_exit(f, 7);
	ASSERT_EXIT_CODE(7, c->container);
	ASSERT_STATUS(EXITED, c->container);

	if (other) {
		TEST_ASSERT_EQUAL_INT(7, worker_join(other));
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, c->container, NULL));
}

/* It does not matter what there is to read, or why it is not possible to read */
static void test_cancel_before_the_wait(void)
{
	for (int i = 0; i < 6; i++) {
		int ends[2];
		struct cancelled c;

		open_cancel(ends);
		prepare(&c, i % 2, ends[0]);

		if (i / 2 == 0) {
			TEST_ASSERT_EQUAL_INT(1, write(ends[1], "x", 1));
		} else if (i / 2 == 1) {
			close(ends[1]);
		} else {
			close(ends[0]);
		}

		TEST_ASSERT_EQUAL_INT(1, cancelled_worker(&c));
		assert_goes_on(&c, NULL);

		if (i / 2 != 2) {
			close(ends[0]);
		}

		if (i / 2 != 1) {
			close(ends[1]);
		}
	}
}

static void test_cancel_during_the_wait(void)
{
	for (int i = 0; i < 4; i++) {
		int ends[2];
		struct cancelled c;
		struct worker cancelled, other;

		open_cancel(ends);
		prepare(&c, i % 2, ends[0]);

		worker_start(&cancelled, cancelled_worker, &c);
		fake_wait_executing(fake_last(), 1);
		TEST_ASSERT_TRUE(worker_wait_blocked(&cancelled));

		/* Only one of them is cancelled */

		worker_start(&other, wait_worker, c.container);
		TEST_ASSERT_TRUE(worker_wait_blocked(&other));

		if (i < 2) {
			TEST_ASSERT_EQUAL_INT(1, write(ends[1], "x", 1));
		}

		close(ends[1]);
		TEST_ASSERT_EQUAL_INT(1, worker_join(&cancelled));

		assert_goes_on(&c, &other);
		close(ends[0]);
	}
}

/* Until somebody cancels it, it is the same as without a file descriptor */
static void test_cancel_never(void)
{
	for (int start = 0; start < 2; start++) {
		int ends[2];
		struct cancelled c;
		struct worker worker;

		open_cancel(ends);
		prepare(&c, start, ends[0]);

		worker_start(&worker, cancelled_worker, &c);
		fake_wait_executing(fake_last(), 1);
		TEST_ASSERT_TRUE(worker_wait_blocked(&worker));

		/* Long enough for some looks at the file descriptor */

		usleep(200000);
		TEST_ASSERT_FALSE(worker.finished);

		fake_exit(fake_last(), 7);
		TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
		TEST_ASSERT_EQUAL_INT(7, c.status);
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, c.container, NULL));
		close(ends[0]);
		close(ends[1]);
	}
}

/* The result is more important */
static void test_cancel_after_the_end(void)
{
	int ends[2];
	struct cancelled c;

	open_cancel(ends);
	prepare(&c, false, ends[0]);
	finish_container(c.container, fake_last());

	TEST_ASSERT_EQUAL_INT(1, write(ends[1], "x", 1));
	TEST_ASSERT_EQUAL_INT(0, cancelled_worker(&c));
	TEST_ASSERT_EQUAL_INT(0, c.status);

	/* The same for a detached container, because nobody waits for it */

	c.start = true;
	TEST_ASSERT_EQUAL_INT(0, cancelled_worker(&c));
	TEST_ASSERT_EQUAL_INT(0, c.status);
	ASSERT_STATUS(RUNNING, c.container);
	finish_container(c.container, fake_last());

	close(ends[0]);
	close(ends[1]);
}

/* It is not started again, and the wait is not a failure to start */
static void test_cancel_auto_remove(void)
{
	int ends[2];
	const struct ocre_container_args args = {.auto_remove = true};
	struct cancelled c = {
		.container = ocre_context_create_container(context, "image.wasm", "c", false, &args, NULL),
		.start = true,
	};

	TEST_ASSERT_NOT_NULL(c.container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_hold_container(context, c.container));
	open_cancel(ends);
	close(ends[1]);
	c.cancel_fd = ends[0];

	TEST_ASSERT_EQUAL_INT(1, cancelled_worker(&c));
	TEST_ASSERT_EQUAL_PTR(c.container, ocre_context_get_container_by_id(context, "c", NULL));
	ASSERT_STATUS(RUNNING, c.container);

	/* As the shell after Ctrl-C. The container can already be gone before the second wait. */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(c.container, NULL));

	while (ocre_context_get_container_by_id(context, "c", NULL)) {
		usleep(1000);
	}

	capture_start();
	const int rc = ocre_container_wait(c.container, NULL, ends[0], NULL);
	capture_stop();
	TEST_ASSERT_EQUAL_INT(-1, rc);
	TEST_ASSERT_EQUAL_STRING("", captured_stderr);
	TEST_ASSERT_EQUAL_STRING("", captured_stdout);

	ocre_container_release(c.container);
	close(ends[0]);
}

/* Kill */

static void test_kill(void)
{
	struct ocre_container *container = start_container("c");
	struct worker wait;

	fake.exit_code = 77;

	worker_start(&wait, wait_worker, container);
	TEST_ASSERT_TRUE(worker_wait_blocked(&wait));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(1, fake_last()->killed);
	TEST_ASSERT_EQUAL_INT(77, worker_join(&wait));
	ASSERT_STATUS(STOPPED, container);

	/* It can be started again, and what the user wanted before does not count anymore */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	finish_container(container, fake_last());
	ASSERT_STATUS(EXITED, container);
}

static void test_kill_foreground(void)
{
	struct ocre_container *container = create_foreground_container();
	struct worker start;

	worker_start(&start, start_worker, container);
	fake_wait_executing(fake_last(), 1);
	TEST_ASSERT_TRUE(worker_wait_blocked(&start));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, worker_join(&start));
	ASSERT_STATUS(STOPPED, container);
}

static void test_kill_reports_failure(void)
{
	struct ocre_container *container = start_container("c");

	fake.kill_result = -5;
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_kill(container, NULL));
	ASSERT_STATUS(RUNNING, container);
	fake.kill_result = 0;

	/* It ends by itself, and this does not change if somebody asks */

	finish_container(container, fake_last());
	ASSERT_STATUS(EXITED, container);
	ASSERT_STATUS(EXITED, container);
}

/* Send kill while the container is exiting by itself */
static void test_kill_race_with_exit(void)
{
	struct ocre_container *container = create_container("c");

	for (int i = 0; i < 300; i++) {
		struct worker wait;

		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		worker_start(&wait, wait_worker, container);
		fake_exit(fake_last(), 0);
		const int rc = ocre_container_kill(container, NULL);
		TEST_ASSERT_EQUAL_INT(0, worker_join(&wait));
		TEST_ASSERT_EQUAL_INT(rc ? OCRE_CONTAINER_STATUS_EXITED : OCRE_CONTAINER_STATUS_STOPPED,
				      ocre_container_get_status(container));
	}

	TEST_ASSERT_EQUAL_INT(300, fake_last()->executed);
}

/* Stop, pause and unpause */

static void test_stop(void)
{
	struct ocre_container *container = start_container("c");

	TEST_ASSERT_EQUAL_INT(0, ocre_container_stop(container, NULL));
	TEST_ASSERT_EQUAL_INT(1, fake_last()->stopped);
	TEST_ASSERT_EQUAL_INT(0, fake_last()->killed);

	/* It already got the signal. Somebody has paused it since, and then it could not end. */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_pause(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_stop(container, NULL));
	TEST_ASSERT_EQUAL_INT(1, fake_last()->stopped);
	TEST_ASSERT_EQUAL_INT(1, fake_last()->unpaused);
	ASSERT_STATUS(RUNNING, container);

	/* It decides to exit */

	fake_exit(fake_last(), 2);
	ASSERT_EXIT_CODE(2, container);
	ASSERT_STATUS(STOPPED, container);
}

/* For the threads that stop a container and wait. The time is short enough for a test. */

static int stop_timeout_ms;
static int stop_cancel_fd;
static struct ocre_error stop_error;

static int stop_worker(void *arg)
{
	return ocre_container_stop_and_wait(arg, stop_timeout_ms, stop_cancel_fd, &stop_error);
}

static int kill_worker(void *arg)
{
	return ocre_container_kill_and_wait(arg, stop_cancel_fd, &stop_error);
}

/* Until the runtime engine was called. The other thread keeps the mutex from then on until it waits. */
static void wait_for_count(atomic_int *count, int expected)
{
	while (*count < expected) {
		usleep(1000);
	}
}

static void test_stop_and_wait(void)
{
	struct worker stop;
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	stop_timeout_ms = 60000;
	stop_cancel_fd = -1;
	worker_start(&stop, stop_worker, container);
	wait_for_count(&f->stopped, 1);
	fake_exit(f, 2);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&stop));
	TEST_ASSERT_EQUAL_INT(0, f->killed);

	/* The stack is free, also if nobody asks for the status. On a device, the next container can need the memory.
	 */

	TEST_ASSERT_EQUAL_INT(0, threads);
	ASSERT_STATUS(STOPPED, container);

	/* It does not want to end */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_stop_and_wait(container, 20, -1, &stop_error));
	TEST_ASSERT_EQUAL_INT(1, fake_last()->killed);
	TEST_ASSERT_EQUAL_INT(0, threads);
	ASSERT_STATUS(STOPPED, container);

	/* This is not a success, because nobody knows what the user expects */

	TEST_ASSERT_EQUAL_INT(-1, ocre_container_stop_and_wait(container, 20, -1, &stop_error));
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NOT_RUNNING, stop_error.code);
	ocre_error_clear(&stop_error);
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_kill_and_wait(container, -1, &stop_error));
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NOT_RUNNING, stop_error.code);
	ocre_error_clear(&stop_error);
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_stop_and_wait(NULL, 20, -1, NULL));

	/* The number of a runtime engine that fails must not look as if this was cancelled */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	fake.stop_result = fake.kill_result = 1;
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_stop_and_wait(container, 20, -1, &stop_error));
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NOT_RUNNING, stop_error.code);
	ocre_error_clear(&stop_error);
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_kill_and_wait(container, -1, &stop_error));
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NOT_RUNNING, stop_error.code);
	ocre_error_clear(&stop_error);
	fake.stop_result = fake.kill_result = 0;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill_and_wait(container, -1, &stop_error));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill_and_wait(container, -1, &stop_error));
	TEST_ASSERT_EQUAL_INT(0, threads);
	ASSERT_STATUS(STOPPED, container);
}

/* It ends, and somebody starts it again before the other thread could look. The new run must not be killed. */
static void test_stop_and_wait_for_one_run(void)
{
	struct worker stop;
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	stop_timeout_ms = 300;
	stop_cancel_fd = -1;
	worker_start(&stop, stop_worker, container);
	wait_for_count(&f->stopped, 1);
	fake_exit(f, 0);

	while (ocre_container_start(container, NULL)) {
		usleep(1000);
	}

	TEST_ASSERT_EQUAL_INT(0, worker_join(&stop));
	usleep(400000);
	ASSERT_STATUS(RUNNING, container);
	TEST_ASSERT_EQUAL_INT(0, fake_last()->killed);
	finish_container(container, fake_last());
}

static void test_cancel_stop(void)
{
	int ends[2];
	struct worker stop;
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	make_short_pipe(ends);
	TEST_ASSERT_EQUAL_INT(0, fcntl(ends[0], F_SETFL, O_NONBLOCK));
	stop_timeout_ms = 60000;
	stop_cancel_fd = ends[0];

	worker_start(&stop, stop_worker, container);
	wait_for_count(&f->stopped, 1);
	TEST_ASSERT_EQUAL_INT(1, write(ends[1], "x", 1));
	TEST_ASSERT_EQUAL_INT(1, worker_join(&stop));
	TEST_ASSERT_NULL(stop_error.text);
	ASSERT_STATUS(RUNNING, container);

	/* Its thread takes some time after it was killed */

	fake.ignores_kill = true;
	worker_start(&stop, kill_worker, container);
	wait_for_count(&f->killed, 1);
	TEST_ASSERT_EQUAL_INT(1, write(ends[1], "x", 1));
	TEST_ASSERT_EQUAL_INT(1, worker_join(&stop));
	fake.ignores_kill = false;

	fake_exit(f, 0);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
	TEST_ASSERT_EQUAL_INT(1, f->killed);
	close(ends[0]);
	close(ends[1]);
}

static void test_stop_reports_failure(void)
{
	struct ocre_container *container = start_container("c");

	fake.stop_result = -1;
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_stop(container, NULL));
	ASSERT_STATUS(RUNNING, container);

	finish_container(container, fake_last());
	ASSERT_STATUS(EXITED, container);
}

static void test_pause_and_unpause(void)
{
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	for (int i = 1; i <= 2; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_container_pause(container, NULL));
		ASSERT_STATUS(PAUSED, container);
		TEST_ASSERT_EQUAL_INT(i, f->paused);

		TEST_ASSERT_EQUAL_INT(0, ocre_container_unpause(container, NULL));
		ASSERT_STATUS(RUNNING, container);
		TEST_ASSERT_EQUAL_INT(i, f->unpaused);
	}

	finish_container(container, f);
}

static void test_pause_failure_keeps_it_running(void)
{
	struct ocre_container *container = start_container("c");

	fake.pause_result = -1;
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_pause(container, NULL));
	ASSERT_STATUS(RUNNING, container);

	finish_container(container, fake_last());
}

static void test_unpause_failure_keeps_it_paused(void)
{
	struct ocre_container *container = start_container("c");

	TEST_ASSERT_EQUAL_INT(0, ocre_container_pause(container, NULL));

	fake.unpause_result = -1;
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_unpause(container, NULL));
	ASSERT_STATUS(PAUSED, container);

	fake.unpause_result = 0;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_unpause(container, NULL));
	finish_container(container, fake_last());
}

static void test_not_supported_by_the_runtime(void)
{
	struct ocre_container *container = start_minimal_container();

	TEST_ASSERT_NOT_EQUAL(0, ocre_container_stop(container, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_pause(container, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_unpause(container, NULL));
	ASSERT_STATUS(RUNNING, container);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
}

/* Wrong states */

static void assert_only_start_is_allowed(struct ocre_container *container, ocre_container_status_t status)
{
	const struct fake_container *f = fake_last();

	TEST_ASSERT_NOT_EQUAL(0, ocre_container_stop(container, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_pause(container, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_unpause(container, NULL));

	/* The runtime engine should not even be called */

	TEST_ASSERT_EQUAL_INT(0, f->stopped + f->killed + f->paused + f->unpaused);
	TEST_ASSERT_EQUAL_INT(status, ocre_container_get_status(container));
}

static void test_signals_before_start_fail(void)
{
	assert_only_start_is_allowed(create_container("c"), OCRE_CONTAINER_STATUS_CREATED);
}

static void test_signals_after_exit_fail(void)
{
	struct ocre_container *container = start_container("c");
	finish_container(container, fake_last());

	assert_only_start_is_allowed(container, OCRE_CONTAINER_STATUS_EXITED);
}

static void test_pause_while_paused_fails(void)
{
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	TEST_ASSERT_EQUAL_INT(0, ocre_container_pause(container, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_pause(container, NULL));
	TEST_ASSERT_EQUAL_INT(1, f->paused);
	ASSERT_STATUS(PAUSED, container);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_unpause(container, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_unpause(container, NULL));
	TEST_ASSERT_EQUAL_INT(1, f->unpaused);
	ASSERT_STATUS(RUNNING, container);

	finish_container(container, f);
}

static void test_stop_while_paused(void)
{
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	TEST_ASSERT_EQUAL_INT(0, ocre_container_pause(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_stop(container, NULL));

	/* It has to run to be able to end. First it was asked to end. */

	TEST_ASSERT_EQUAL_INT(1, f->stopped);
	TEST_ASSERT_EQUAL_INT(1, f->unpaused);
	TEST_ASSERT_EQUAL_INT(0, f->unpaused_before_request);
	ASSERT_STATUS(RUNNING, container);

	fake_exit(f, 2);
	ASSERT_EXIT_CODE(2, container);
	ASSERT_STATUS(STOPPED, container);
}

static void test_kill_while_paused(void)
{
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	fake.exit_code = OCRE_W_EXITCODE(0, OCRE_SIGNAL_KILL);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_pause(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(1, f->killed);
	TEST_ASSERT_EQUAL_INT(1, f->unpaused);
	TEST_ASSERT_EQUAL_INT(0, f->unpaused_before_request);

	int status;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(0, OCRE_SIGNAL_KILL), status);

	/* The next time, it is not paused */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	ASSERT_STATUS(RUNNING, container);
	finish_container(container, f);
}

static void test_stop_and_kill_failures_keep_it_paused(void)
{
	struct ocre_container *container = start_container("c");
	struct fake_container *f = fake_last();

	TEST_ASSERT_EQUAL_INT(0, ocre_container_pause(container, NULL));

	/* If this fails, the container must not continue */

	fake.stop_result = -1;
	fake.kill_result = -1;
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_stop(container, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, f->unpaused);
	ASSERT_STATUS(PAUSED, container);

	fake.stop_result = 0;

	for (int result = 1; result >= -1; result -= 2) {
		fake.unpause_result = result;
		TEST_ASSERT_NOT_EQUAL(0, ocre_container_stop(container, NULL));
		ASSERT_STATUS(PAUSED, container);
	}

	fake.unpause_result = 0;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_unpause(container, NULL));
	finish_container(container, f);
}

/* The library for Linux does not have this. For the variant of the firmware, check container_log.c. */
/* Here, the program around the library has the log. On the boards, the library itself has it. */
#ifndef OCRE_TEST_BOARD_DIRECTORY
static void test_logs_and_attach_are_not_supported(void)
{
	const struct ocre_container_args args = {.interactive = true};
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", "c", true, &args, NULL);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_GREATER_THAN_INT(STDERR_FILENO, fake_last()->fds[0]);
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_logs(container, true, -1, STDOUT_FILENO, STDERR_FILENO, NULL));
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_attach(container, -1, STDOUT_FILENO, STDERR_FILENO, NULL, NULL));

	finish_container(container, fake_last());
}
#else
SKIPPED_TEST(test_logs_and_attach_are_not_supported, "They are supported on the boards. container_log.c tests them.")
#endif

static void test_null_container(void)
{
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_start(NULL, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_stop(NULL, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_kill(NULL, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_pause(NULL, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_unpause(NULL, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_wait(NULL, NULL, -1, NULL));
	TEST_ASSERT_NULL(ocre_container_get_id(NULL));
	TEST_ASSERT_NULL(ocre_container_get_image(NULL));
	TEST_ASSERT_FALSE(ocre_container_is_detached(NULL));
	ASSERT_STATUS(UNKNOWN, NULL);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_created_container_does_not_run);
	RUN_TEST(test_start_detached);
	RUN_TEST(test_start_limits_the_stack);
	RUN_TEST(test_start_foreground_returns_after_exit);
	RUN_TEST(test_start_foreground_that_exits_at_once);
	RUN_TEST(test_start_returns_only_when_ready);
	RUN_TEST(test_start_again);
	RUN_TEST(test_start_again_without_wait);
	RUN_TEST(test_start_running_fails);
	RUN_TEST(test_start_without_threads_fails);
	RUN_TEST(test_start_after_another_has_ended);
	RUN_TEST(test_auto_remove);
	RUN_TEST(test_auto_remove_with_waiters);
	RUN_TEST(test_auto_remove_start_failure);
	RUN_TEST(test_auto_remove_detached);
	RUN_TEST(test_auto_remove_detached_with_waiters);
	RUN_TEST(test_auto_remove_detached_that_exits_at_once);
	RUN_TEST(test_auto_remove_detached_start_failure);
	RUN_TEST(test_auto_remove_detached_twice);
	RUN_TEST(test_auto_remove_detached_while_destroying);
	RUN_TEST(test_auto_remove_start_without_context);
	RUN_TEST(test_auto_remove_while_destroying);
	RUN_TEST(test_hold);
	RUN_TEST(test_hold_invalid);
	RUN_TEST(test_stress);
	RUN_TEST(test_exit_status_is_the_same_as_posix);
	RUN_TEST(test_wait_exit_codes);
	RUN_TEST(test_wait_again_returns_the_same);
	RUN_TEST(test_wait_before_start_fails);
	RUN_TEST(test_wait_many);
	RUN_TEST(test_wait_many_and_start_again);
	RUN_TEST(test_wait_ignores_spurious_wakeups);
	RUN_TEST(test_cancel_before_the_wait);
	RUN_TEST(test_cancel_during_the_wait);
	RUN_TEST(test_cancel_never);
	RUN_TEST(test_cancel_after_the_end);
	RUN_TEST(test_cancel_auto_remove);
	RUN_TEST(test_kill);
	RUN_TEST(test_kill_foreground);
	RUN_TEST(test_kill_reports_failure);
	RUN_TEST(test_kill_race_with_exit);
	RUN_TEST(test_stop);
	RUN_TEST(test_stop_and_wait);
	RUN_TEST(test_stop_and_wait_for_one_run);
	RUN_TEST(test_cancel_stop);
	RUN_TEST(test_stop_reports_failure);
	RUN_TEST(test_pause_and_unpause);
	RUN_TEST(test_pause_failure_keeps_it_running);
	RUN_TEST(test_unpause_failure_keeps_it_paused);
	RUN_TEST(test_not_supported_by_the_runtime);
	RUN_TEST(test_signals_before_start_fail);
	RUN_TEST(test_signals_after_exit_fail);
	RUN_TEST(test_pause_while_paused_fails);
	RUN_TEST(test_stop_while_paused);
	RUN_TEST(test_kill_while_paused);
	RUN_TEST(test_stop_and_kill_failures_keep_it_paused);
	RUN_TEST(test_logs_and_attach_are_not_supported);
	RUN_TEST(test_null_container);
	return UNITY_END();
}
