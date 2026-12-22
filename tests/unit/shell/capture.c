/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>

#include <unity.h>

#include "capture.h"

#define CAPTURE_SIZE 16384

char captured_stdout[CAPTURE_SIZE];
char captured_stderr[CAPTURE_SIZE];

static char *const outputs[] = {captured_stdout, captured_stderr};
static int files[2];
static int saved[2];

/* Do not assert anything while the output is redirected, because nobody would see it */

void capture_start(void)
{
	fflush(NULL);

	for (int i = 0; i < 2; i++) {
		files[i] = memfd_create("output", 0);
		saved[i] = dup(STDOUT_FILENO + i);
		dup2(files[i], STDOUT_FILENO + i);
	}
}

void capture_stop(void)
{
	fflush(NULL);

	for (int i = 0; i < 2; i++) {
		dup2(saved[i], STDOUT_FILENO + i);
		close(saved[i]);

		ssize_t len = pread(files[i], outputs[i], CAPTURE_SIZE - 1, 0);
		close(files[i]);
		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, len);
		outputs[i][len] = '\0';
	}
}
