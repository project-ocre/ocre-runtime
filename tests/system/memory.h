/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_MEMORY_H
#define OCRE_TEST_MEMORY_H

#include <stdio.h>

#include <sys/types.h>

#include <unity.h>

/* The sanitizers use much more memory than Ocre */
#if defined(__SANITIZE_ADDRESS__)
#define OCRE_TEST_SANITIZER 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define OCRE_TEST_SANITIZER 1
#endif
#endif

/* The memory that is really in use by a process, without the files. This includes the stacks. */
static inline int anonymous_memory_kb(pid_t pid)
{
	char path[64];
	char line[256];
	int kb = -1;

	snprintf(path, sizeof(path), "/proc/%d/status", (int)pid);

	FILE *f = fopen(path, "r");
	TEST_ASSERT_NOT_NULL_MESSAGE(f, path);

	while (kb < 0 && fgets(line, sizeof(line), f)) {
		sscanf(line, "RssAnon: %d kB", &kb);
	}

	fclose(f);

	TEST_ASSERT_GREATER_THAN_INT_MESSAGE(0, kb, "Unknown memory usage");

	return kb;
}

#endif /* OCRE_TEST_MEMORY_H */
