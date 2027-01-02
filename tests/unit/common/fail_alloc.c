/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifdef __ZEPHYR__
#include <zephyr/kernel.h>
#endif

#ifdef CONFIG_SHARED_MULTI_HEAP
#include <zephyr/multi_heap/shared_multi_heap.h>
#endif

#include "fail_alloc.h"

/* The linker replaces the functions of the C library by these. Check ocre_add_unit_test(). */

void *__real_malloc(size_t size);
void *__real_calloc(size_t count, size_t size);
void *__real_realloc(void *p, size_t size);
void *__real_aligned_alloc(size_t alignment, size_t size);
char *__real_strdup(const char *s);

static OCRE_TEST_THREAD_LOCAL int remaining = 0;
static OCRE_TEST_THREAD_LOCAL bool all_the_next = false;
static OCRE_TEST_THREAD_LOCAL bool failed = false;
static OCRE_TEST_THREAD_LOCAL size_t max_size = 0; /* 0 if there is none */

#ifdef OCRE_TEST_BOARD_DIRECTORY
static intptr_t test_thread;

static intptr_t get_thread(void)
{
#ifdef __ZEPHYR__
	return (intptr_t)k_current_get();
#else
	return gettid();
#endif
}

/* The system and the other programs use the same functions */
static bool is_test_thread(void)
{
	return get_thread() == test_thread;
}

static void set_test_thread(void)
{
	test_thread = get_thread();
}
#else
static bool is_test_thread(void)
{
	return true;
}

static void set_test_thread(void)
{
}
#endif

void fail_alloc_start(int n)
{
	set_test_thread();
	remaining = n;
	all_the_next = false;
	failed = false;
}

void fail_alloc_from(int n)
{
	fail_alloc_start(n);
	all_the_next = true;
}

void fail_alloc_above(size_t size)
{
	set_test_thread();
	max_size = size;
	failed = false;
}

bool fail_alloc_stop(void)
{
	remaining = 0;
	max_size = 0;

	return failed;
}

/* On the boards, the C library is a part of the firmware, so the linker has also replaced the calls between its
 * functions. For the code under test, they are only one allocation.
 */
static OCRE_TEST_THREAD_LOCAL bool inside = false;

void fail_alloc_pause(bool paused)
{
	inside = paused;
}

static bool is_active(void)
{
	return (remaining || max_size) && !inside && is_test_thread();
}

static bool should_fail(size_t size)
{
	const bool too_large = max_size && size > max_size;

	if (!too_large && (remaining == 0 || --remaining > 0)) {
		return false;
	}

	remaining = all_the_next ? 1 : remaining;
	failed = true;
	errno = ENOMEM;

	return true;
}

void *__wrap_malloc(size_t size)
{
	return is_active() && should_fail(size) ? NULL : __real_malloc(size);
}

void *__wrap_calloc(size_t count, size_t size)
{
	if (!is_active()) {
		return __real_calloc(count, size);
	}

	if (should_fail(count * size)) {
		return NULL;
	}

	inside = true;
	void *p = __real_calloc(count, size);
	inside = false;

	return p;
}

/* On Zephyr, ocre_platform_malloc() uses this one */
void *__wrap_aligned_alloc(size_t alignment, size_t size)
{
	if (!is_active()) {
		return __real_aligned_alloc(alignment, size);
	}

	if (should_fail(size)) {
		return NULL;
	}

	inside = true;
	void *p = __real_aligned_alloc(alignment, size);
	inside = false;

	return p;
}

/* And these, if the board has external RAM */
#ifdef CONFIG_SHARED_MULTI_HEAP
void *__real_shared_multi_heap_aligned_alloc(enum shared_multi_heap_attr attr, size_t alignment, size_t size);
void *__real_shared_multi_heap_realloc(enum shared_multi_heap_attr attr, void *p, size_t size);

void *__wrap_shared_multi_heap_aligned_alloc(enum shared_multi_heap_attr attr, size_t alignment, size_t size)
{
	return is_active() && should_fail(size) ? NULL : __real_shared_multi_heap_aligned_alloc(attr, alignment, size);
}

void *__wrap_shared_multi_heap_realloc(enum shared_multi_heap_attr attr, void *p, size_t size)
{
	return is_active() && should_fail(size) ? NULL : __real_shared_multi_heap_realloc(attr, p, size);
}
#endif

void *__wrap_realloc(void *p, size_t size)
{
	if (!is_active()) {
		return __real_realloc(p, size);
	}

	if (should_fail(size)) {
		return NULL;
	}

	inside = true;
	p = __real_realloc(p, size);
	inside = false;

	return p;
}

char *__wrap_strdup(const char *s)
{
	if (!is_active()) {
		return __real_strdup(s);
	}

	if (should_fail(strlen(s) + 1)) {
		return NULL;
	}

	inside = true;
	char *copy = __real_strdup(s);
	inside = false;

	return copy;
}
