/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Zephyr gives each character to a function of the console. Ocre only prints its messages there, with printk(). The
 * standard output and the standard error are the same, but the shell writes to the streams of its user.
 */

#include <stddef.h>
#include <stdbool.h>
#include <unistd.h>

#include <zephyr/sys/libc-hooks.h>
#include <zephyr/sys/printk-hooks.h>

#include <unity.h>

#include <ocre/platform/stream.h>

#include "capture.h"

#define CAPTURE_SIZE 4096

char captured_stdout[CAPTURE_SIZE];
char captured_stderr[CAPTURE_SIZE];

static size_t sizes[2];
static printk_hook_fn_t console;
static int files[2];

static int add_output(int c)
{
	if (sizes[0] < CAPTURE_SIZE - 1) {
		captured_stdout[sizes[0]++] = (char)c;
	}

	return c;
}

static int add_message(int c)
{
	/* The console needs it, and the other systems do not have it */

	if (c != '\r' && sizes[1] < CAPTURE_SIZE - 1) {
		captured_stderr[sizes[1]++] = (char)c;
	}

	return c;
}

/* What the user of a shell gets */
static bool write_output(void *number, const void *data, size_t len)
{
	for (size_t i = 0; i < len; i++) {
		if (number) {
			add_message(((const char *)data)[i]);
		} else {
			add_output(((const char *)data)[i]);
		}
	}

	return true;
}

int captured_file(int number)
{
	return files[number - 1];
}

int captured_number(int fd)
{
	for (int i = 0; console && i < 2; i++) {
		if (fd == files[i]) {
			return i + 1;
		}
	}

	return fd;
}

void capture_start(void)
{
	for (int i = 0; i < 2; i++) {
		files[i] = ocre_platform_open_stream(
			&(struct ocre_platform_stream){.write = write_output, .arg = i ? files : NULL});
		if (files[i] < 0 && i) {
			close(files[0]);
		}
		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, files[i]);
	}

	sizes[0] = sizes[1] = 0;
	console = __printk_get_hook();
	__stdout_hook_install(add_output);
	__printk_hook_install(add_message);
}

void capture_stop(void)
{
	if (!console) {
		return;
	}

	__stdout_hook_install(console);
	__printk_hook_install(console);
	console = NULL;
	close(files[0]);
	close(files[1]);
	captured_stdout[sizes[0]] = '\0';
	captured_stderr[sizes[1]] = '\0';
}
