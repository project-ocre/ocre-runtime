/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../util/string_array.h"
#include "info.h"

enum kind {
	TEXT,
	NUMBER,
	LIST,
};

/* There are files with these names. Add new ones, but never change what the existing ones mean. */
static const struct setting {
	const char *name;
	enum kind kind;
	size_t offset;
} settings[] = {
	{"platform", TEXT, offsetof(struct ocre_oci_info, platform)},
	{"created", TEXT, offsetof(struct ocre_oci_info, created)},
	{"runtime", TEXT, offsetof(struct ocre_oci_info, runtime)},
	{"aot", TEXT, offsetof(struct ocre_oci_info, aot)},
	{"workdir", TEXT, offsetof(struct ocre_oci_info, workdir)},
	{"program", TEXT, offsetof(struct ocre_oci_info, program)},
	{"program_layer", TEXT, offsetof(struct ocre_oci_info, program_layer)},
	{"program_offset", NUMBER, offsetof(struct ocre_oci_info, program_offset)},
	{"program_size", NUMBER, offsetof(struct ocre_oci_info, program_size)},
	{"size", NUMBER, offsetof(struct ocre_oci_info, size)},
	{"others", NUMBER, offsetof(struct ocre_oci_info, others)},
	{"layer", LIST, offsetof(struct ocre_oci_info, layers)},
	{"compressed", LIST, offsetof(struct ocre_oci_info, compressed)},
	{"entrypoint", LIST, offsetof(struct ocre_oci_info, entrypoint)},
	{"cmd", LIST, offsetof(struct ocre_oci_info, command)},
	{"env", LIST, offsetof(struct ocre_oci_info, environment)},
	{"volume", LIST, offsetof(struct ocre_oci_info, volumes)},
	{"port", LIST, offsetof(struct ocre_oci_info, ports)},
	{"need", LIST, offsetof(struct ocre_oci_info, needs)},
	{"label", LIST, offsetof(struct ocre_oci_info, labels)},
};

#define SETTINGS_COUNT	(sizeof(settings) / sizeof(settings[0]))

/* Digits of UINT64_MAX, and the zero */
#define MAX_NUMBER_SIZE 21

static void *member(const struct ocre_oci_info *info, const struct setting *setting)
{
	return (char *)info + setting->offset;
}

/* Add a setting to the data. If data is NULL, only count. Returns the new length. */
static size_t put(char *data, size_t len, const char *name, const char *value)
{
	const size_t size = strlen(name) + strlen("=") + strlen(value) + 1;

	if (data) {
		snprintf(data + len, size, "%s=%s", name, value);
	}

	return len + size;
}

static size_t put_all(char *data, const struct ocre_oci_info *info)
{
	size_t len = 0;
	char number[MAX_NUMBER_SIZE];

	for (size_t i = 0; i < SETTINGS_COUNT; i++) {
		const struct setting *setting = &settings[i];
		const void *value = member(info, setting);

		if (setting->kind == NUMBER) {
			snprintf(number, sizeof(number), "%" PRIu64, *(const uint64_t *)value);
			len = put(data, len, setting->name, number);
		} else if (setting->kind == LIST) {
			for (char *const *item = *(char **const *)value; item && *item; item++) {
				len = put(data, len, setting->name, *item);
			}
		} else if (*(char *const *)value) {
			len = put(data, len, setting->name, *(char *const *)value);
		}
	}

	return len;
}

char *ocre_oci_info_encode(const struct ocre_oci_info *info, size_t *len)
{
	*len = put_all(NULL, info);

	char *data = malloc(*len);
	if (data) {
		put_all(data, info);
	}

	return data;
}

static int get_text(char **text, const char *value)
{
	if (*text) {
		errno = EINVAL;
		return -1;
	}

	*text = strdup(value);
	if (!*text) {
		/* Not each system does it, and otherwise the file would seem to be damaged */

		errno = ENOMEM;
		return -1;
	}

	return 0;
}

static int get_number(uint64_t *number, const char *value)
{
	char *end;

	/* strtoull() would also take spaces and signs */

	errno = 0;
	*number = strtoull(value, &end, 10);
	if (*value < '0' || *value > '9' || *end || errno) {
		errno = EINVAL;
		return -1;
	}

	return 0;
}

static int get_item(char ***list, const char *value)
{
	/* The size includes the NULL at the end */

	const size_t size = ocre_util_string_array_size((const char **)*list);
	const size_t count = size ? size - 1 : 0;

	char **new_list = realloc(*list, (count + 2) * sizeof(char *));
	if (!new_list) {
		errno = ENOMEM;
		return -1;
	}

	*list = new_list;
	new_list[count] = strdup(value);
	new_list[count + 1] = NULL;

	if (!new_list[count]) {
		errno = ENOMEM;
		return -1;
	}

	return 0;
}

static int get(struct ocre_oci_info *info, const char *text)
{
	const char *value = strchr(text, '=');
	if (!value) {
		errno = EINVAL;
		return -1;
	}

	const size_t len = value - text;

	value++;

	for (size_t i = 0; i < SETTINGS_COUNT; i++) {
		const struct setting *setting = &settings[i];

		if (strlen(setting->name) != len || memcmp(setting->name, text, len)) {
			continue;
		}

		switch (setting->kind) {
			case TEXT:
				return get_text(member(info, setting), value);
			case NUMBER:
				return get_number(member(info, setting), value);
			case LIST:
				return get_item(member(info, setting), value);
		}
	}

	return 0;
}

int ocre_oci_info_decode(const char *data, size_t len, struct ocre_oci_info *info)
{
	memset(info, 0, sizeof(*info));

	while (len) {
		const char *end = memchr(data, '\0', len);
		if (!end) {
			errno = EINVAL;
			return -1;
		}

		if (get(info, data)) {
			return -1;
		}

		len -= end + 1 - data;
		data = end + 1;
	}

	/* Without these, no container can start */

	if (!info->platform || !info->program_layer) {
		errno = EINVAL;
		return -1;
	}

	return 0;
}

void ocre_oci_info_clear(struct ocre_oci_info *info)
{
	for (size_t i = 0; i < SETTINGS_COUNT; i++) {
		void *value = member(info, &settings[i]);

		if (settings[i].kind == TEXT) {
			free(*(char **)value);
		} else if (settings[i].kind == LIST) {
			ocre_util_string_array_free(*(char ***)value);
		}
	}

	memset(info, 0, sizeof(*info));
}
