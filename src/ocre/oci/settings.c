/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/error.h>

#include "../util/string_array.h"
#include "info.h"
#include "settings.h"

static size_t count(const char *const *list)
{
	size_t n = 0;

	while (list && list[n]) {
		n++;
	}

	return n;
}

/* Copy the strings of a list behind the ones that are there. The array has room for them. */
static bool append(char **array, size_t *used, const char *const *list)
{
	for (size_t i = 0; list && list[i]; i++) {
		array[*used] = strdup(list[i]);
		if (!array[*used]) {
			return false;
		}

		(*used)++;
	}

	return true;
}

/* The last part of the name of the image, without tag and digest: "hello" for ghcr.io/user/hello:1.0 */
static char *get_program_name(const char *image)
{
	const char *slash = strrchr(image, '/');
	const char *name = slash ? slash + 1 : image;

	return strndup(name, strcspn(name, ":@"));
}

char **ocre_oci_arguments(const struct ocre_oci_info *info, const char *image, const char *entrypoint,
			  const char *const *arguments, struct ocre_error *error)
{
	const char *const given[] = {entrypoint && *entrypoint ? entrypoint : NULL, NULL};
	const char *const *first = entrypoint ? given : (const char *const *)info->entrypoint;
	const char *const *rest = arguments;

	if (entrypoint && !info->program) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "The image has only one program, so it is not possible to choose another one");
		return NULL;
	}

	if (!count(arguments)) {
		rest = entrypoint ? NULL : (const char *const *)info->command;
	}

	if (info->program && !count(first) && (!rest || !rest[0] || !*rest[0])) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "There is no program to run. Without an entrypoint, the first argument is the program");
		return NULL;
	}

	/* 2 more: the name of the program of an artifact, and NULL */

	char **result = calloc(count(first) + count(rest) + 2, sizeof(char *));
	size_t used = 0;

	if (!result) {
		goto no_memory;
	}

	if (!info->program) {
		result[used] = get_program_name(image);
		if (!result[used]) {
			goto no_memory;
		}

		used++;
	}

	if (append(result, &used, first) && append(result, &used, rest)) {
		return result;
	}

no_memory:
	ocre_util_string_array_free(result);
	ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");

	return NULL;
}

/* Copy the variables. One with a name that is already there takes its place. A name without a value removes it. */
static bool set_variables(char **array, size_t *used, const char *const *list)
{
	for (size_t i = 0; list && list[i]; i++) {
		const size_t len = strcspn(list[i], "=");
		size_t place = 0;

		while (place < *used && (strcspn(array[place], "=") != len || memcmp(array[place], list[i], len))) {
			place++;
		}

		if (!list[i][len]) {
			if (place < *used) {
				free(array[place]);
				memmove(&array[place], &array[place + 1], (*used - place) * sizeof(*array));
				(*used)--;
			}

			continue;
		}

		char *copy = strdup(list[i]);

		if (!copy) {
			return false;
		}

		if (place == *used) {
			(*used)++;
		} else {
			free(array[place]);
		}

		array[place] = copy;
	}

	return true;
}

char **ocre_oci_environment(const struct ocre_oci_info *info, const char *const *environment, struct ocre_error *error)
{
	const char *const *defaults = (const char *const *)info->environment;
	char **result = calloc(count(defaults) + count(environment) + 1, sizeof(char *));
	size_t used = 0;

	if (result && set_variables(result, &used, defaults) && set_variables(result, &used, environment)) {
		return result;
	}

	ocre_util_string_array_free(result);
	ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");

	return NULL;
}
