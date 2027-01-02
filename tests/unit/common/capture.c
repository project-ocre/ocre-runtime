/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* For Linux and NuttX. Zephyr has capture_zephyr.c. */

#define _GNU_SOURCE

#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#ifndef OCRE_TEST_BOARD_DIRECTORY
#include <sys/mman.h>
#endif
#include <unistd.h>

#include "capture.h"

#ifdef OCRE_TEST_BOARD_DIRECTORY
#define CAPTURE_SIZE		  4096
#define memfd_create(name, flags) open(OCRE_TEST_BOARD_DIRECTORY "/" name, O_RDWR | O_CREAT | O_TRUNC, 0600)
#else
#define CAPTURE_SIZE 16384
#endif

char captured_stdout[CAPTURE_SIZE];
char captured_stderr[CAPTURE_SIZE];

static char *const outputs[] = {captured_stdout, captured_stderr};
static int files[2];
static int saved[2];
static bool capturing;

/* The sanitizers write their reports to the standard error and end the program. They must not be lost. */
void __sanitizer_set_report_fd(void *fd) __attribute__((weak));

static void set_report_fd(int fd)
{
	if (__sanitizer_set_report_fd) {
		__sanitizer_set_report_fd((void *)(intptr_t)fd);
	}
}

/* Do not assert anything while the output is redirected, because nobody would see it */

void capture_start(void)
{
	fflush(NULL);

	for (int i = 0; i < 2; i++) {
		files[i] = i ? memfd_create("stderr", 0) : memfd_create("stdout", 0);
		saved[i] = dup(STDOUT_FILENO + i);
		dup2(files[i], STDOUT_FILENO + i);
	}

	set_report_fd(saved[1]);
	capturing = true;
}

int captured_file(int number)
{
	return number;
}

int captured_number(int fd)
{
	return fd;
}

void capture_stop(void)
{
	/* A test that failed in between calls this from its tearDown() */

	if (!capturing) {
		return;
	}

	fflush(NULL);
	capturing = false;
	set_report_fd(STDERR_FILENO);

	for (int i = 0; i < 2; i++) {
		dup2(saved[i], STDOUT_FILENO + i);
		close(saved[i]);

		ssize_t len = pread(files[i], outputs[i], CAPTURE_SIZE - 1, 0);
		close(files[i]);
		outputs[i][len > 0 ? len : 0] = '\0';
	}
}
