/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_THREAD_VALUE_H
#define OCRE_TEST_THREAD_VALUE_H

#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>

#ifdef __ZEPHYR__
#include <zephyr/kernel.h>
#elif defined(__NuttX__)
#include <unistd.h>
#else
#include <pthread.h>
#endif

/* More threads than any test has */
#define THREAD_VALUES 16

/**
 * A number for each thread, which is 0 until the thread sets it. A thread that sets one also has to set it to 0 again
 * before it ends. This is for the functions that a test replaces, so that only the thread of the test notices it. The
 * boards do not have __thread, or only with an option that each thread needs memory for.
 */
typedef struct {
	atomic_uintptr_t threads[THREAD_VALUES]; /* 0 if nobody has this place */
	atomic_int values[THREAD_VALUES];
} thread_value;

static inline uintptr_t thread_value_self(void)
{
#ifdef __ZEPHYR__
	return (uintptr_t)k_current_get();
#elif defined(__NuttX__)
	return (uintptr_t)gettid();
#else
	return (uintptr_t)pthread_self();
#endif
}

static inline int thread_value_get(thread_value *value)
{
	for (int i = 0; i < THREAD_VALUES; i++) {
		if (atomic_load(&value->threads[i]) == thread_value_self()) {
			return atomic_load(&value->values[i]);
		}
	}

	return 0;
}

static inline void thread_value_set(thread_value *value, int number)
{
	for (int i = 0; i < THREAD_VALUES; i++) {
		if (atomic_load(&value->threads[i]) == thread_value_self()) {
			atomic_store(&value->values[i], number);

			if (!number) {
				atomic_store(&value->threads[i], 0);
			}

			return;
		}
	}

	for (int i = 0; number && i < THREAD_VALUES; i++) {
		uintptr_t nobody = 0;

		if (atomic_compare_exchange_strong(&value->threads[i], &nobody, thread_value_self())) {
			atomic_store(&value->values[i], number);
			return;
		}
	}

	if (number) {
		abort();
	}
}

#endif /* OCRE_TEST_THREAD_VALUE_H */
