/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "container_config.h"
#include "util/string_array.h"

/* There are files with these names. Add new ones, but never change what the existing ones mean. */

#define IMAGE	     "image"
#define IMAGE_DIGEST "image_digest"
#define RUNTIME	     "runtime"
#define ENTRYPOINT   "entrypoint"
#define DETACHED     "detached"
#define AUTO_REMOVE  "auto_remove"
#define INTERACTIVE  "interactive"
#define RESTART	     "restart"
#define ARGUMENT     "arg"
#define ENVIRONMENT  "env"
#define CAPABILITY   "capability"
#define MOUNT	     "mount"
#define DEVICE	     "device"
#define NO_NEED	     "no_need"

/* Add a setting to the data. If data is NULL, only count. Returns the new length. */
static size_t put(char *data, size_t len, const char *name, const char *value)
{
	if (!value) {
		return len;
	}

	size_t size = strlen(name) + strlen("=") + strlen(value) + 1;

	if (data) {
		snprintf(data + len, size, "%s=%s", name, value);
	}

	return len + size;
}

static size_t put_array(char *data, size_t len, const char *name, char *const *values)
{
	for (; values && *values; values++) {
		len = put(data, len, name, *values);
	}

	return len;
}

static size_t put_all(char *data, const struct ocre_container_config *config)
{
	size_t len = 0;

	len = put(data, len, IMAGE, config->image);
	len = put(data, len, IMAGE_DIGEST, config->image_digest);
	len = put(data, len, RUNTIME, config->runtime);
	len = put(data, len, ENTRYPOINT, config->entrypoint);
	len = put(data, len, DETACHED, config->detached ? "1" : NULL);
	len = put(data, len, AUTO_REMOVE, config->auto_remove ? "1" : NULL);
	len = put(data, len, INTERACTIVE, config->interactive ? "1" : NULL);
	len = put(data, len, RESTART, config->restart);
	len = put_array(data, len, ARGUMENT, config->argv);
	len = put_array(data, len, ENVIRONMENT, config->envp);
	len = put_array(data, len, CAPABILITY, config->capabilities);
	len = put_array(data, len, MOUNT, config->mounts);
	len = put_array(data, len, DEVICE, config->devices);
	len = put_array(data, len, NO_NEED, config->no_needs);

	return len;
}

char *ocre_container_config_encode(const struct ocre_container_config *config, size_t *len)
{
	*len = put_all(NULL, config);

	char *data = malloc(*len ? *len : 1);
	if (data) {
		put_all(data, config);
	}

	return data;
}

static int get_bool(bool *setting, const char *value)
{
	if (strcmp(value, "0") && strcmp(value, "1")) {
		errno = EINVAL;
		return -1;
	}

	*setting = value[0] == '1';

	return 0;
}

static int get_string(char **setting, const char *value)
{
	if (*setting) {
		errno = EINVAL;
		return -1;
	}

	*setting = strdup(value);

	return *setting ? 0 : -1;
}

static int get(struct ocre_container_config *config, const char *setting)
{
	const char *value = strchr(setting, '=');
	if (!value) {
		errno = EINVAL;
		return -1;
	}

	size_t len = value - setting;
	value++;

#define IS(name) (len == strlen(name) && !memcmp(setting, name, len))

	if (IS(IMAGE)) {
		return get_string(&config->image, value);
	} else if (IS(IMAGE_DIGEST)) {
		return get_string(&config->image_digest, value);
	} else if (IS(RUNTIME)) {
		return get_string(&config->runtime, value);
	} else if (IS(ENTRYPOINT)) {
		return get_string(&config->entrypoint, value);
	} else if (IS(DETACHED)) {
		return get_bool(&config->detached, value);
	} else if (IS(AUTO_REMOVE)) {
		return get_bool(&config->auto_remove, value);
	} else if (IS(INTERACTIVE)) {
		return get_bool(&config->interactive, value);
	} else if (IS(RESTART)) {
		return get_string(&config->restart, value);
	} else if (IS(ARGUMENT)) {
		return ocre_util_string_array_append(&config->argv, value);
	} else if (IS(ENVIRONMENT)) {
		return ocre_util_string_array_append(&config->envp, value);
	} else if (IS(CAPABILITY)) {
		return ocre_util_string_array_append(&config->capabilities, value);
	} else if (IS(MOUNT)) {
		return ocre_util_string_array_append(&config->mounts, value);
	} else if (IS(DEVICE)) {
		return ocre_util_string_array_append(&config->devices, value);
	} else if (IS(NO_NEED)) {
		return ocre_util_string_array_append(&config->no_needs, value);
	}

#undef IS

	return 0;
}

int ocre_container_config_decode(const char *data, size_t len, struct ocre_container_config *config)
{
	memset(config, 0, sizeof(*config));

	while (len) {
		const char *end = memchr(data, '\0', len);
		if (!end) {
			errno = EINVAL;
			return -1;
		}

		if (get(config, data)) {
			return -1;
		}

		len -= end + 1 - data;
		data = end + 1;
	}

	return 0;
}

void ocre_container_config_clear(struct ocre_container_config *config)
{
	free(config->image);
	free(config->image_digest);
	free(config->runtime);
	free(config->entrypoint);
	free(config->restart);
	ocre_util_string_array_free(config->argv);
	ocre_util_string_array_free(config->envp);
	ocre_util_string_array_free(config->capabilities);
	ocre_util_string_array_free(config->mounts);
	ocre_util_string_array_free(config->devices);
	ocre_util_string_array_free(config->no_needs);

	memset(config, 0, sizeof(*config));
}
