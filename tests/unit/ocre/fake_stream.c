/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __ZEPHYR__
#include <sys/eventfd.h>
#endif

#include <unity.h>

#include <ocre/platform/stream.h>

#include "fake_stream.h"

#define STREAMS 32

static struct {
	int fd;
	struct ocre_platform_stream functions;
} streams[STREAMS];

int fake_stream_count;
bool fake_stream_fails;

void fake_stream_reset(void)
{
	fake_stream_count = 0;
	fake_stream_fails = false;
}

/* This replaces the one of the boards. Linux has none. */
int __wrap_ocre_platform_open_stream(const struct ocre_platform_stream *stream);

int __wrap_ocre_platform_open_stream(const struct ocre_platform_stream *stream)
{
	if (fake_stream_count == STREAMS) {
		/* This would look like the failure that some tests ask for */

		fprintf(stderr, "The test needs more than %d streams\n", STREAMS);
		abort();
	}

	if (fake_stream_fails) {
		errno = ENFILE;
		return -1;
	}

#ifdef __ZEPHYR__
	/* It has no device for this, and nobody uses the file */

	int fd = eventfd(0, 0);
#else
	int fd = open("/dev/null", O_RDWR | O_CLOEXEC);
#endif

	streams[fake_stream_count].fd = fd;
	streams[fake_stream_count].functions = *stream;
	fake_stream_count++;

	return fd;
}

static const struct ocre_platform_stream *find(const struct fake_container *f, int number)
{
	/* The same file descriptor can be used again later, so the last one is the correct one */

	for (int i = fake_stream_count - 1; i >= 0; i--) {
		if (streams[i].fd == f->fds[number]) {
			return &streams[i].functions;
		}
	}

	TEST_FAIL_MESSAGE("The output of the container is not logged");

	return NULL;
}

bool fake_stream_write(const struct fake_container *f, int number, const char *text)
{
	const struct ocre_platform_stream *functions = find(f, number);

	return functions->write(functions->arg, text, strlen(text));
}

bool fake_stream_wait(const struct fake_container *f, int number, int timeout_ms)
{
	const struct ocre_platform_stream *functions = find(f, number);

	return functions->wait(functions->arg, timeout_ms);
}
