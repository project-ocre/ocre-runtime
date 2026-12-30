/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The restart policy of a container in the Ocre Library. The rules themselves are in restart.c.
 *
 * The time only passes when the test says so.
 */

#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

#include "ocre_fixture.h"

#define KILLED OCRE_W_EXITCODE(0, OCRE_SIGNAL_KILL)

int __real_clock_gettime(clockid_t clock, struct timespec *ts);
int __real_pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex, const struct timespec *deadline);

static int64_t now_ms;
static int64_t deadline_ms; /* When the container starts again. 0 if it is not waiting for this. */

int __wrap_clock_gettime(clockid_t clock, struct timespec *ts)
{
	/* The date can change at any time, so it must not be used */

	if (clock != CLOCK_MONOTONIC) {
		return __real_clock_gettime(clock, ts);
	}

	const int64_t now = __atomic_load_n(&now_ms, __ATOMIC_SEQ_CST);

	*ts = (struct timespec){.tv_sec = now / 1000, .tv_nsec = now % 1000 * 1000000};

	return 0;
}

int __wrap_pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex, const struct timespec *deadline)
{
	struct timespec ts;
	const int64_t ms = (int64_t)deadline->tv_sec * 1000 + deadline->tv_nsec / 1000000;

	if (__atomic_load_n(&now_ms, __ATOMIC_SEQ_CST) >= ms) {
		return ETIMEDOUT;
	}

	__atomic_store_n(&deadline_ms, ms, __ATOMIC_SEQ_CST);

	__real_clock_gettime(CLOCK_MONOTONIC, &ts);
	ts.tv_nsec += 1000000;
	if (ts.tv_nsec >= 1000000000) {
		ts.tv_nsec -= 1000000000;
		ts.tv_sec++;
	}

	int rc = __real_pthread_cond_timedwait(cond, mutex, &ts);

	__atomic_store_n(&deadline_ms, 0, __ATOMIC_SEQ_CST);

	/* It has to look at the time of the test again. Until then, it is as if it had returned without a reason, which
	 * POSIX allows. This also means that a notification at this moment is not lost.
	 */

	return rc == ETIMEDOUT ? 0 : rc;
}

int __real_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*start)(void *), void *arg);
int __real_pthread_join(pthread_t thread, void **value);

static atomic_int threads;	  /* That were created, and not joined yet */
static atomic_int threads_before; /* The same, when the last one was created */

int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*start)(void *), void *arg)
{
	threads_before = threads;

	const int rc = __real_pthread_create(thread, attr, start, arg);

	threads += !rc;

	return rc;
}

int __wrap_pthread_join(pthread_t thread, void **value)
{
	const int rc = __real_pthread_join(thread, value);

	threads -= !rc;

	return rc;
}

static void sleep_ms(int ms)
{
	nanosleep(&(struct timespec){.tv_nsec = ms * 1000000L}, NULL);
}

static void advance(int ms)
{
	__atomic_add_fetch(&now_ms, ms, __ATOMIC_SEQ_CST);
}

/* Wait until the container is waiting. Returns for how long it is going to do it. */
static int get_delay(void)
{
	int64_t deadline;

	while (!(deadline = __atomic_load_n(&deadline_ms, __ATOMIC_SEQ_CST))) {
		sleep_ms(1);
	}

	return deadline - now_ms;
}

/* A thread needs some time to do something wrong */
static void assert_does_not_start(const struct fake_container *f, int executed)
{
	advance(1000000);
	sleep_ms(20);
	TEST_ASSERT_EQUAL_INT(executed, f->executed);
}

void setUp(void)
{
	now_ms = 5000;
	deadline_ms = 0;
	threads = 0;
	ocre_fixture_set_up();
}

void tearDown(void)
{
	ocre_fixture_tear_down();
}

static struct ocre_container *start_with_runtime(const char *policy, const char *runtime)
{
	const struct ocre_container_args args = {.runtime = runtime, .restart = policy};
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", "c", true, &args, NULL);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	return container;
}

static struct ocre_container *start(const char *policy)
{
	return start_with_runtime(policy, NULL);
}

/* End the current run, and wait until the container waits for the next one */
static int exit_and_get_delay(struct fake_container *f, int status)
{
	fake_exit(f, status);

	return get_delay();
}

static void test_always(void)
{
	static const char *const policies[] = {"always", "unless-stopped"};

	for (int i = 0; i < 2; i++) {
		struct ocre_container *container = start(policies[i]);
		struct fake_container *f = fake_last();
		int delay = 100;

		for (int run = 1; run < 12; run++) {
			TEST_ASSERT_EQUAL_INT(delay, exit_and_get_delay(f, run % 2));
			ASSERT_STATUS(EXITED, container);
			ASSERT_EXIT_CODE(run % 2, container);

			advance(delay - 1);
			sleep_ms(5);
			TEST_ASSERT_EQUAL_INT(run, f->executed);

			advance(1);
			fake_wait_executing(f, run + 1);
			ASSERT_STATUS(RUNNING, container);

			delay = delay * 2 < 60000 ? delay * 2 : 60000;
		}

		/* It is still the same instance */

		TEST_ASSERT_EQUAL_INT(i + 1, fake.count);
		TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	}
}

static void test_delay_after_a_long_run(void)
{
	struct ocre_container *container = start("always");
	struct fake_container *f = fake_last();

	for (int run = 1; run < 4; run++) {
		advance(exit_and_get_delay(f, 1));
		fake_wait_executing(f, run + 1);
	}

	/* The time in between does not count. The lock makes sure that the run has begun. */

	ASSERT_STATUS(RUNNING, container);
	advance(9999);
	TEST_ASSERT_EQUAL_INT(800, exit_and_get_delay(f, 1));
	advance(800);
	fake_wait_executing(f, 5);
	ASSERT_STATUS(RUNNING, container);
	advance(10000);
	TEST_ASSERT_EQUAL_INT(100, exit_and_get_delay(f, 1));
}

static void test_on_failure(void)
{
	static const int failures[] = {
		OCRE_W_EXITCODE(1, 0),
		OCRE_W_EXITCODE(0, OCRE_SIGNAL_ABORT),
		OCRE_W_EXITCODE(OCRE_EXIT_CODE_NOT_EXECUTED, 0),
		-1,
	};
	struct ocre_container *container = start("on-failure");
	struct fake_container *f = fake_last();

	for (int i = 0; i < 4; i++) {
		advance(exit_and_get_delay(f, failures[i]));
		fake_wait_executing(f, i + 2);
	}

	fake_exit(f, 0);
	ASSERT_EXIT_CODE(0, container);
	assert_does_not_start(f, 5);
	ASSERT_STATUS(EXITED, container);
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_kill(container, NULL));
}

static void test_max_retries(void)
{
	struct ocre_container *container = start("on-failure:2");
	struct fake_container *f = fake_last();

	/* The user can start it again, and then it is as if it was the first time */

	for (int i = 0; i < 2; i++) {
		TEST_ASSERT_EQUAL_INT(100, exit_and_get_delay(f, 1));
		advance(100);
		fake_wait_executing(f, 3 * i + 2);
		TEST_ASSERT_EQUAL_INT(200, exit_and_get_delay(f, 1));
		advance(200);
		fake_wait_executing(f, 3 * i + 3);

		fake_exit(f, 3);
		ASSERT_EXIT_CODE(3, container);
		assert_does_not_start(f, 3 * i + 3);
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	}
}

static void test_no(void)
{
	struct ocre_container *container = start("no");

	fake_exit(fake_last(), 1);
	ASSERT_EXIT_CODE(1, container);
	assert_does_not_start(fake_last(), 1);
}

static void test_kill_and_stop_while_waiting(void)
{
	int (*const functions[])(struct ocre_container *, struct ocre_error *) = {ocre_container_kill,
										  ocre_container_stop};

	/* The runtime engine does not even need to support this */

	struct ocre_container *container = start_with_runtime("always", "fake/minimal");
	struct fake_container *f = fake_last();

	for (int i = 0; i < 2; i++) {
		exit_and_get_delay(f, 4);
		ASSERT_STATUS(EXITED, container);
		TEST_ASSERT_EQUAL_INT(0, functions[i](container, NULL));
		ASSERT_STATUS(STOPPED, container);
		ASSERT_EXIT_CODE(4, container);
		assert_does_not_start(f, i + 1);
		TEST_ASSERT_NOT_EQUAL(0, functions[i](container, NULL));
		TEST_ASSERT_EQUAL_INT(0, f->killed + f->stopped);

		/* Until the user starts it */

		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	}

	advance(exit_and_get_delay(f, 1));
	fake_wait_executing(f, 4);
}

static void test_pause_while_waiting(void)
{
	struct ocre_container *container = start("always");
	struct fake_container *f = fake_last();

	exit_and_get_delay(f, 0);
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_pause(container, NULL));
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_unpause(container, NULL));
	advance(100);
	fake_wait_executing(f, 2);

	/* While it is paused, it does not end, so there is nothing to start again */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_pause(container, NULL));
	assert_does_not_start(f, 2);
	ASSERT_STATUS(PAUSED, container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
	assert_does_not_start(f, 2);
}

static void test_start_while_waiting(void)
{
	struct ocre_container *container = start("always");
	struct fake_container *f = fake_last();

	for (int run = 1; run < 4; run++) {
		advance(exit_and_get_delay(f, 1));
		fake_wait_executing(f, run + 1);
	}

	TEST_ASSERT_EQUAL_INT(800, exit_and_get_delay(f, 1));

	/* It does not wait anymore, and this is the first time again */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(5, f->executed);
	ASSERT_STATUS(RUNNING, container);
	TEST_ASSERT_NOT_EQUAL(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(100, exit_and_get_delay(f, 1));
}

/* Several callers find it waiting. The first one starts it again, and it can end and wait again before the others look.
 * A container never has two threads: nobody would join the first one, and both would use the same runtime context.
 */
static void test_start_race(void)
{
	struct ocre_container *container = start("always");

	fake_exit(fake_last(), 0);
	get_delay();

	pthread_mutex_lock(&fake.mutex);
	fake.exit_at_once = true;
	pthread_mutex_unlock(&fake.mutex);

	for (int i = 0; i < 300; i++) {
		struct worker workers[4];

		for (size_t j = 0; j < sizeof(workers) / sizeof(workers[0]); j++) {
			worker_start(&workers[j], start_worker, container);
		}

		/* It can also run at that moment, and then the result is an error */

		for (size_t j = 0; j < sizeof(workers) / sizeof(workers[0]); j++) {
			worker_join(&workers[j]);
		}

		if (threads != 1) {
			/* The cleanup would wait forever */

			printf("%s:%d:test_start_race:FAIL: The container has %d threads\n", __FILE__, __LINE__,
			       threads);
			fflush(stdout);
			_exit(1);
		}
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
	ASSERT_STATUS(STOPPED, container);
	TEST_ASSERT_EQUAL_INT(0, threads);
}

static void test_remove_while_waiting(void)
{
	struct ocre_container *container = start("always");
	const struct fake_container *f = fake_last();

	exit_and_get_delay(fake_last(), 0);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	TEST_ASSERT_EQUAL_INT(1, f->destroyed);
	assert_does_not_start(f, 1);
}

static void test_destroy_while_waiting(void)
{
	struct ocre_context *other = ocre_create_context(tmp_path("other"), NULL);
	const struct ocre_container_args args = {.restart = "always"};

	TEST_ASSERT_NOT_NULL(other);
	store_image(ocre_context_get_working_directory(other), "image.wasm", NULL);

	struct ocre_container *container = ocre_context_create_container(other, "image.wasm", "c", true, &args, NULL);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	exit_and_get_delay(fake_last(), 0);
	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(other));
	TEST_ASSERT_EQUAL_INT(1, fake_last()->destroyed);
	assert_does_not_start(fake_last(), 1);
}

static void test_kill_and_stop_while_running(void)
{
	struct ocre_container *container = start("always");
	struct fake_container *f = fake_last();

	fake.exit_code = KILLED;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	ASSERT_EXIT_CODE(KILLED, container);
	assert_does_not_start(f, 1);

	/* It decides how it ends, but not if it starts again */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_stop(container, NULL));
	fake_exit(f, 5);
	ASSERT_EXIT_CODE(5, container);
	assert_does_not_start(f, 2);
}

static int kill_worker(void *container)
{
	return ocre_container_kill(container, NULL);
}

/* The runtime engine has nothing to kill anymore, but we do not know yet that the container has ended */
static void test_kill_while_exiting(void)
{
	struct ocre_container *container = start("always");
	struct worker worker;

	fake.kill_result = -1;
	worker_start(&worker, kill_worker, container);
	get_delay();
	fake_exit(fake_last(), 6);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
	fake.kill_result = 0;

	ASSERT_EXIT_CODE(6, container);
	assert_does_not_start(fake_last(), 1);
}

/* This is not the same: the runtime engine cannot kill it */
static void test_kill_fails(void)
{
	struct ocre_container *container = start("always");
	struct worker worker;

	fake.kill_result = -1;
	worker_start(&worker, kill_worker, container);
	advance(get_delay());
	TEST_ASSERT_NOT_EQUAL(0, worker_join(&worker));
	ASSERT_STATUS(RUNNING, container);
	fake.kill_result = 0;

	/* But it is still what the user wants */

	fake_exit(fake_last(), 6);
	ASSERT_EXIT_CODE(6, container);
	assert_does_not_start(fake_last(), 1);
}

/* The runtime engine cannot kill it until it is ready */
static void test_kill_while_starting(void)
{
	struct ocre_container *container = start("always");
	struct fake_container *f = fake_last();
	struct worker worker;

	exit_and_get_delay(f, 0);
	fake.never_ready = true;
	advance(100);
	fake_wait_executing(f, 2);

	worker_start(&worker, kill_worker, container);
	const bool blocked = worker_wait_blocked(&worker);
	const int killed = f->killed;

	fake_set_ready();
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
	TEST_ASSERT_TRUE(blocked);
	TEST_ASSERT_EQUAL_INT(0, killed);
	TEST_ASSERT_EQUAL_INT(1, f->killed);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
	assert_does_not_start(f, 2);

	/* Being ready the last time does not count */

	fake.never_ready = true;
	worker_start(&worker, start_worker, container);
	fake_wait_executing(f, 3);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	fake_set_ready();
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
}

/* Nobody asks if it is ready when it starts again, but this must not count for the next start of the user */
static void test_start_after_many_runs(void)
{
	struct ocre_container *container = start("always");
	struct fake_container *f = fake_last();
	struct worker worker;

	for (int run = 1; run < 4; run++) {
		advance(exit_and_get_delay(f, 0));
		fake_wait_executing(f, run + 1);
	}

	exit_and_get_delay(f, 0);
	fake.never_ready = true;
	worker_start(&worker, start_worker, container);
	fake_wait_executing(f, 5);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	fake_set_ready();
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
}

static void test_wait_for_each_run(void)
{
	struct ocre_container *container = start("always");
	struct fake_container *f = fake_last();
	struct worker worker;

	for (int run = 1; run < 5; run++) {
		worker_start(&worker, wait_worker, container);
		TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
		advance(exit_and_get_delay(f, run));
		TEST_ASSERT_EQUAL_INT(run, worker_join(&worker));
		fake_wait_executing(f, run + 1);
	}
}

/* Whatever comes first, it does not run after it was killed */
static void test_kill_race(void)
{
	struct ocre_container *container = start("always");
	struct fake_container *f = fake_last();

	pthread_mutex_lock(&fake.mutex);
	fake.exit_at_once = true;
	pthread_mutex_unlock(&fake.mutex);

	for (int i = 0; i < 300; i++) {
		fake_exit(f, 0);
		advance(60000);
		sleep_ms(i % 3);
		TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));

		const int executed = f->executed;

		advance(60000);
		ASSERT_STATUS(STOPPED, container);
		TEST_ASSERT_EQUAL_INT(executed, f->executed);
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	}
}

static int stop_all_worker(void *timeout_ms)
{
	return ocre_context_stop_containers(context, *(int *)timeout_ms);
}

static int destroy_worker(void *arg)
{
	(void)arg;

	return ocre_destroy_context(context);
}

static int deinitialize_worker(void *arg)
{
	(void)arg;
	ocre_deinitialize();

	return 0;
}

/* Wait until the worker has done what it can, let the time pass, and get its result */
static int join_after(struct worker *worker, int ms)
{
	TEST_ASSERT_TRUE(worker_wait_blocked(worker));
	advance(ms);

	return worker_join(worker);
}

/* For example an AOT image that only calculates. The application still has to be able to end, or reset the device. */
static void test_container_that_does_not_end(void)
{
	int timeout_ms = 1000;
	struct worker worker;
	struct ocre_container *container = start("no");
	struct fake_container *f = fake_last();

	fake.ignores_kill = true;

	worker_start(&worker, stop_all_worker, &timeout_ms);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	TEST_ASSERT_EQUAL_INT(1, f->stopped);
	TEST_ASSERT_EQUAL_INT(0, f->killed);

	/* It is killed when its time is over, and after some more time this gives up */

	advance(1000);
	while (!f->killed) {
		sleep_ms(1);
	}

	TEST_ASSERT_NOT_EQUAL(0, join_after(&worker, 60000));
	ASSERT_STATUS(RUNNING, container);

	/* The same without a time to stop */

	timeout_ms = 0;
	worker_start(&worker, stop_all_worker, &timeout_ms);
	TEST_ASSERT_NOT_EQUAL(0, join_after(&worker, 60000));

	/* A context cannot go while one of its containers runs, and the runtime engine cannot go either */

	worker_start(&worker, destroy_worker, NULL);
	TEST_ASSERT_NOT_EQUAL(0, join_after(&worker, 60000));
	TEST_ASSERT_EQUAL_PTR(container, ocre_context_get_container_by_id(context, "c", NULL));
	ASSERT_STATUS(RUNNING, container);

	worker_start(&worker, deinitialize_worker, NULL);
	join_after(&worker, 60000);
	TEST_ASSERT_EQUAL_INT(0, fake.deinit_count);
	TEST_ASSERT_EQUAL_INT(0, f->destroyed);

	/* Everything works again when it has ended */

	fake_exit(f, 3);
	ASSERT_EXIT_CODE(3, container);
	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(context));
	TEST_ASSERT_EQUAL_INT(1, f->destroyed);
}

static void test_invalid(void)
{
	static const struct {
		const char *policy;
		bool detached;
		bool auto_remove;
	} cases[] = {
		{"always", false, false},  {"always", true, true},	  {"on-failure", false, false},
		{"always:1", true, false}, {"on-failure:x", true, false}, {"", true, false},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		const struct ocre_container_args args = {
			.restart = cases[i].policy,
			.auto_remove = cases[i].auto_remove,
		};

		TEST_ASSERT_NULL(
			ocre_context_create_container(context, "image.wasm", "c", cases[i].detached, &args, NULL));
	}

	/* This is the same as nothing */

	const struct ocre_container_args args = {.restart = "no", .auto_remove = true};

	TEST_ASSERT_NOT_NULL(ocre_context_create_container(context, "image.wasm", "c", false, &args, NULL));
}

/* On a small device, there is only memory for one stack. So the one of the last container has to be free. */
static void test_start_after_one_that_has_removed_itself(void)
{
	const struct ocre_container_args args = {.auto_remove = true};
	struct ocre_container *first = ocre_context_create_container(context, "image.wasm", "a", false, &args, NULL);
	struct ocre_container *second = ocre_context_create_container(context, "image.wasm", "b", false, NULL, NULL);

	TEST_ASSERT_NOT_NULL(first);
	TEST_ASSERT_NOT_NULL(second);
	fake.exit_at_once = true;

	const int before = threads;

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(first, NULL));
	TEST_ASSERT_EQUAL_INT(before + 1, threads);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(second, NULL));
	TEST_ASSERT_EQUAL_INT(before, threads_before);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_always);
	RUN_TEST(test_delay_after_a_long_run);
	RUN_TEST(test_on_failure);
	RUN_TEST(test_max_retries);
	RUN_TEST(test_no);
	RUN_TEST(test_kill_and_stop_while_waiting);
	RUN_TEST(test_pause_while_waiting);
	RUN_TEST(test_start_while_waiting);
	RUN_TEST(test_start_race);
	RUN_TEST(test_remove_while_waiting);
	RUN_TEST(test_destroy_while_waiting);
	RUN_TEST(test_kill_and_stop_while_running);
	RUN_TEST(test_kill_while_exiting);
	RUN_TEST(test_kill_fails);
	RUN_TEST(test_kill_while_starting);
	RUN_TEST(test_start_after_many_runs);
	RUN_TEST(test_wait_for_each_run);
	RUN_TEST(test_kill_race);
	RUN_TEST(test_container_that_does_not_end);
	RUN_TEST(test_start_after_one_that_has_removed_itself);
	RUN_TEST(test_invalid);
	return UNITY_END();
}
