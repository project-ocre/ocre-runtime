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
#include <sys/types.h>

/** A thread that calls a function which can block */
struct worker {
	int (*func)(void *arg);
	void *arg;
	pthread_t thread;
	pid_t tid;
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

/** @brief Wait for the function to finish, and get what it returned */
int worker_join(struct worker *worker);

#endif /* OCRE_TEST_WORKER_H */
