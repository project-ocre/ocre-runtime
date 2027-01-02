/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_WORKER_H
#define OCRE_TEST_WORKER_H

#include <pthread.h>
#include <stdbool.h>

/* How long worker_wait_blocked() sleeps before it looks again, in microseconds */
#ifdef OCRE_TEST_BOARD_DIRECTORY
#define OCRE_TEST_WORKER_PAUSE 1000
#else
#define OCRE_TEST_WORKER_PAUSE 50
#endif

/** A thread that calls a function which can block */
struct worker {
	int (*func)(void *arg);
	void *arg;
	pthread_t thread;
	bool started;
	bool finished;
	int result;
};

/** @brief Call func(arg) in a new thread */
void worker_start(struct worker *worker, int (*func)(void *arg), void *arg);

/**
 * @brief Wait until the function is blocked, or until it returns
 *
 * This looks at the state of the threads in the kernel, so the tests do not have to guess how long that takes. It also
 * waits until all the other threads sleep, because the function could only wait for a lock that one of them has.
 *
 * @return true if it is blocked, false if it returned
 */
bool worker_wait_blocked(struct worker *worker);

/**
 * @brief Tell if all the other threads sleep at this moment
 *
 * For worker_wait_blocked(). Each system has its own one. A thread does not count as one that sleeps if it only waits
 * until somebody reads our output.
 */
bool worker_others_sleep(void);

/** @brief How many threads there are. On the boards, also the ones of the system. Each system has its own one. */
int worker_count_threads(void);

/**
 * @brief Use the processor for a moment, without sleeping
 *
 * In a loop, this is a thread that runs. In the simulator of Zephyr, the time would stand still in an empty loop.
 */
void worker_compute(void);

/** @brief Wait for the function to finish, and get what it returned */
int worker_join(struct worker *worker);

#endif /* OCRE_TEST_WORKER_H */
