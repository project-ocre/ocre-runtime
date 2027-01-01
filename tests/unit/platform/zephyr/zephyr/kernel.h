/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef FAKE_KERNEL_H
#define FAKE_KERNEL_H

#include <pthread.h>
#include <stdint.h>

/* The part of the interface of Zephyr that we use */

#define K_FOREVER		     0

#define K_MUTEX_DEFINE(name)	     pthread_mutex_t name = PTHREAD_MUTEX_INITIALIZER
#define k_mutex_lock(mutex, timeout) pthread_mutex_lock(mutex)
#define k_mutex_unlock(mutex)	     pthread_mutex_unlock(mutex)

typedef pthread_t k_tid_t;

#define k_current_get() pthread_self()

/* In fake_http.c. It only counts the milliseconds. */

int32_t k_msleep(int32_t ms);

#endif /* FAKE_KERNEL_H */
