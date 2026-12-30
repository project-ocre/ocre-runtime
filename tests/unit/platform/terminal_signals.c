/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The signals of the user, while this program waits for a container. It can have more threads and its own handlers. */

#define _GNU_SOURCE

#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <time.h>
#include <unistd.h>

#include <ocre/platform/terminal.h>

#include <unity.h>

static const int ending[] = {SIGTERM, SIGHUP, SIGINT};
static struct ocre_platform_signals signals;
static atomic_int handled;

static void handle(int signal)
{
	handled = signal;
}

void setUp(void)
{
	handled = 0;
}

void tearDown(void)
{
	signal(SIGUSR1, SIG_DFL);
}

static int wait_ms(int ms)
{
	const struct timespec timeout = {.tv_sec = ms / 1000, .tv_nsec = ms % 1000 * 1000000L};

	return ppoll(NULL, 0, &timeout, &signals.wait_mask);
}

static void *send(void *signal)
{
	/* This thread does not block anything, so the system gives the signal to it */

	usleep(100000);
	pthread_kill(pthread_self(), *(const int *)signal);

	return NULL;
}

/* A signal is for the whole program. If another thread gets it, the wait ends too. */
static void test_other_thread(void)
{
	for (size_t i = 0; i < sizeof(ending) / sizeof(ending[0]); i++) {
		int number = ending[i];
		pthread_t thread;

		/* Before the signals are blocked, so that the thread does not block them */

		TEST_ASSERT_EQUAL_INT(0, pthread_create(&thread, NULL, send, &number));
		TEST_ASSERT_TRUE(ocre_platform_signals_hold(&signals));
		TEST_ASSERT_EQUAL_INT(-1, wait_ms(10000));
		TEST_ASSERT_EQUAL_INT(EINTR, errno);
		TEST_ASSERT_EQUAL_INT(number, signals.arrived);
		TEST_ASSERT_EQUAL_INT(0, pthread_join(thread, NULL));

		/* Otherwise, this ends the program */

		signals.arrived = 0;
		ocre_platform_signals_release(&signals);
	}
}

/* The same while it uses the terminal */
static void test_other_thread_with_terminal(void)
{
	for (size_t i = 0; i < sizeof(ending) / sizeof(ending[0]); i++) {
		struct ocre_platform_terminal terminal;
		int number = ending[i];
		int ends[2];
		char byte;
		pthread_t thread;

		TEST_ASSERT_EQUAL_INT(0, pipe(ends));
		TEST_ASSERT_EQUAL_INT(0, pthread_create(&thread, NULL, send, &number));
		ocre_platform_terminal_open(&terminal, ends[0]);
		alarm(10);
		TEST_ASSERT_EQUAL_INT(-1, ocre_platform_terminal_read(&terminal, &byte, 1));
		alarm(0);
		TEST_ASSERT_EQUAL_INT(EINTR, errno);
		TEST_ASSERT_EQUAL_INT(0, pthread_join(thread, NULL));
		ocre_platform_terminal_close(&terminal);
		close(ends[0]);
		close(ends[1]);
	}
}

/* What the program handles itself has nothing to do with the container. It gets the signal after the wait. */
static void test_own_signal(void)
{
	signal(SIGUSR1, handle);
	TEST_ASSERT_TRUE(ocre_platform_signals_hold(&signals));

	sigset_t user;

	sigemptyset(&user);
	sigaddset(&user, SIGUSR1);
	pthread_sigmask(SIG_BLOCK, &user, NULL);
	raise(SIGUSR1);
	TEST_ASSERT_EQUAL_INT(0, wait_ms(50));
	TEST_ASSERT_EQUAL_INT(0, handled);
	ocre_platform_signals_release(&signals);
	TEST_ASSERT_EQUAL_INT(SIGUSR1, handled);
	TEST_ASSERT_EQUAL_INT(0, signals.arrived);
}

/* A program that handles one of them itself keeps it */
static void test_own_ending_signal(void)
{
	signal(SIGINT, handle);
	TEST_ASSERT_FALSE(ocre_platform_signals_hold(&signals));
	raise(SIGINT);
	TEST_ASSERT_EQUAL_INT(SIGINT, handled);
	signal(SIGINT, SIG_DFL);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_other_thread);
	RUN_TEST(test_other_thread_with_terminal);
	RUN_TEST(test_own_signal);
	RUN_TEST(test_own_ending_signal);
	return UNITY_END();
}
