/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "fail_alloc.h"

/* The linker replaces the functions of the C library by these. Check ocre_add_unit_test(). */

void *__real_malloc(size_t size);
void *__real_calloc(size_t count, size_t size);
void *__real_realloc(void *p, size_t size);
char *__real_strdup(const char *s);

static __thread int remaining = 0;
static __thread bool failed = false;

void fail_alloc_start(int n)
{
	remaining = n;
	failed = false;
}

bool fail_alloc_stop(void)
{
	remaining = 0;

	return failed;
}

static bool should_fail(void)
{
	if (remaining == 0 || --remaining > 0) {
		return false;
	}

	failed = true;
	errno = ENOMEM;

	return true;
}

void *__wrap_malloc(size_t size)
{
	return should_fail() ? NULL : __real_malloc(size);
}

void *__wrap_calloc(size_t count, size_t size)
{
	return should_fail() ? NULL : __real_calloc(count, size);
}

void *__wrap_realloc(void *p, size_t size)
{
	return should_fail() ? NULL : __real_realloc(p, size);
}

char *__wrap_strdup(const char *s)
{
	return should_fail() ? NULL : __real_strdup(s);
}
