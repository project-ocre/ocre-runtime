/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <unistd.h>

#include <ocre/platform/process_name.h>

/* Where the kernel has put the arguments, and directly after them the environment. This is what it shows as the name.
 * If the last byte of the arguments is not zero anymore, it continues into the environment.
 */
static char *area;
static size_t area_size;

/* The copies are used until the program ends. The attribute is for the sanitizers: without it, the compiler removes the
 * variable, and the copy looks as if it was lost.
 */
static char **arguments __attribute__((used));

/* The array and its strings are one block. Returns NULL if there is not enough memory. */
static char **copy_strings(char **strings, size_t count)
{
	size_t size = (count + 1) * sizeof(char *);

	for (size_t i = 0; i < count; i++) {
		size += strlen(strings[i]) + 1;
	}

	char **copy = calloc(1, size);
	char *text = copy ? (char *)(copy + count + 1) : NULL;

	for (size_t i = 0; copy && i < count; i++) {
		copy[i] = text;
		text = stpcpy(text, strings[i]) + 1;
	}

	return copy;
}

char **ocre_platform_keep_arguments(int argc, char **argv)
{
	size_t count = 0;

	while (environ && environ[count]) {
		count++;
	}

	if (argc < 1) {
		return argv;
	}

	arguments = copy_strings(argv, argc);

	char **environment = arguments ? copy_strings(environ, count) : NULL;

	if (!environment) {
		free(arguments);
		arguments = NULL;
		return argv;
	}

	/* Somebody could have changed the environment before, for example a library. Then a string can be anywhere. */

	char *end = argv[0];

	for (int i = 0; i < argc && argv[i] == end; i++) {
		end += strlen(end) + 1;
	}

	for (size_t i = 0; i < count && environ[i] == end; i++) {
		end += strlen(end) + 1;
	}

	area = argv[0];
	area_size = end - area;
	environ = environment;

	return arguments;
}

void ocre_platform_set_process_name(const char *short_name, const char *format, ...)
{
	va_list args;

	prctl(PR_SET_NAME, short_name);

	if (!area) {
		return;
	}

	memset(area, 0, area_size);
	va_start(args, format);
	vsnprintf(area, area_size, format, args);
	va_end(args);
}
