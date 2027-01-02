/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The other tests need to be sure that a thread waits for what they want, and not only for a lock on the way there */

#include <fcntl.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <string.h>
#include <unistd.h>

#include <unity.h>

#include "skipped.h"
#include "worker.h"

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static sem_t locked, finish;
static atomic_bool computing;
static atomic_bool arrived;

void setUp(void)
{
	sem_init(&locked, 0, 0);
	sem_init(&finish, 0, 0);
	arrived = false;
}

void tearDown(void)
{
}

static int wait_after_the_lock(void *arg)
{
	(void)arg;

	pthread_mutex_lock(&mutex);
	pthread_mutex_unlock(&mutex);
	arrived = true;
	sem_wait(&finish);

	return 0;
}

static int compute(void *arg)
{
	(void)arg;

	pthread_mutex_lock(&mutex);
	sem_post(&locked);

	while (computing) {
		worker_compute();
	}

	pthread_mutex_unlock(&mutex);

	return 0;
}

#ifndef __ZEPHYR__

static int print(void *arg)
{
	(void)arg;

	pthread_mutex_lock(&mutex);
	sem_post(&locked);
	(void)!write(STDOUT_FILENO, "x", 1);
	pthread_mutex_unlock(&mutex);

	return 0;
}

#endif

/* The one with the lock continues after a moment. Returns false if the thread did not even have the lock when it was
 * found to be blocked.
 */
static bool check(int (*holder)(void *arg), int (*release)(void *arg), void *arg)
{
	struct worker first, second, third;

	worker_start(&first, holder, NULL);
	sem_wait(&locked);
	worker_start(&second, wait_after_the_lock, NULL);
	worker_start(&third, release, arg);

	const bool blocked = worker_wait_blocked(&second);
	const bool correct = blocked && arrived;

	sem_post(&finish);
	worker_join(&first);
	worker_join(&second);
	worker_join(&third);

	return correct;
}

static int stop_computing(void *arg)
{
	(void)arg;

	usleep(200000);
	computing = false;

	return 0;
}

static void test_lock_of_a_thread_that_runs(void)
{
	computing = true;
	TEST_ASSERT_TRUE(check(compute, stop_computing, NULL));
}

#ifndef __ZEPHYR__

static int read_output(void *arg)
{
	char data[4096];
	const int *ends = arg;

	usleep(200000);

	return read(ends[0], data, sizeof(data)) > 0 ? 0 : -1;
}

/* Nobody reads the output of the test for a moment */
static void test_lock_of_a_thread_that_prints(void)
{
	int ends[2];
	char data[4096];
	const int old_stdout = dup(STDOUT_FILENO);

	memset(data, 'x', sizeof(data));
	TEST_ASSERT_EQUAL_INT(0, pipe(ends));
	TEST_ASSERT_EQUAL_INT(0, fcntl(ends[1], F_SETFL, O_NONBLOCK));

	while (write(ends[1], data, sizeof(data)) > 0) {
	}

	TEST_ASSERT_EQUAL_INT(0, fcntl(ends[1], F_SETFL, 0));
	dup2(ends[1], STDOUT_FILENO);
	const bool correct = check(print, read_output, ends);
	dup2(old_stdout, STDOUT_FILENO);
	close(old_stdout);
	close(ends[0]);
	close(ends[1]);
	TEST_ASSERT_TRUE(correct);
}

#else
SKIPPED_TEST(test_lock_of_a_thread_that_prints, "On Zephyr, who prints never waits, and there are no pipes")
#endif

static int return_at_once(void *arg)
{
	(void)arg;

	return 5;
}

static void test_function_that_returns(void)
{
	struct worker worker;

	worker_start(&worker, return_at_once, NULL);
	TEST_ASSERT_FALSE(worker_wait_blocked(&worker));
	TEST_ASSERT_EQUAL_INT(5, worker_join(&worker));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_lock_of_a_thread_that_runs);
	RUN_TEST(test_lock_of_a_thread_that_prints);
	RUN_TEST(test_function_that_returns);
	return UNITY_END();
}
