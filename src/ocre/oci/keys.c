/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <dirent.h>
#include <errno.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/error.h>
#include <ocre/platform/log.h>

#include "../util/base64.h"
#include "../util/directory.h"
#include "../util/file.h"
#include "keys.h"

LOG_MODULE_REGISTER(oci_keys, CONFIG_OCRE_LOG_LEVEL);

/* A firmware has an option of the build for this, and the programs for Linux an option of the command line */
#ifdef CONFIG_OCRE_ONLY_SIGNED_IMAGES
static bool keys_are_required = true;
#else
static bool keys_are_required;
#endif

#define BEGIN	     "-----BEGIN PUBLIC KEY-----"
#define END	     "-----END PUBLIC KEY-----"

/* In base64, with the ends of the lines. A key of the right type has 124 characters. */
#define MAX_KEY_TEXT 256

/* What is before the two numbers of a public key: the type ECDSA, the curve P-256, and that both numbers are there */
static const uint8_t header[] = {0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01, 0x06,
				 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00, 0x04};

/* The build makes this file with trusted_keys.py. It has the text of all the keys, with a zero at the end. */

static const char firmware_keys[] = {
#ifdef OCRE_HAS_FIRMWARE_KEYS
#include "trusted_keys.inc"
#else
	'\0',
#endif
};

static int no_memory(struct ocre_error *error)
{
	ocre_error_set(error, OCRE_ERROR_FAILED, "There is not enough memory");

	return -1;
}

/* Returns 1 if this is not a key of the right type */
static int decode_key(const char *text, size_t size, uint8_t *point)
{
	char packed[MAX_KEY_TEXT];
	size_t count = 0;

	for (size_t i = 0; i < size; i++) {
		if (strchr(" \t\r\n", text[i])) {
			continue;
		}

		if (count == sizeof(packed)) {
			return 1;
		}

		packed[count++] = text[i];
	}

	errno = 0;

	uint8_t *data = ocre_util_base64_decode(packed, count, &size);

	if (!data) {
		return errno == ENOMEM ? -1 : 1;
	}

	const bool valid = size == sizeof(header) + OCRE_OCI_ECDSA_SIZE && !memcmp(data, header, sizeof(header)) &&
			   ocre_oci_ecdsa_is_key(data + sizeof(header));

	if (valid) {
		memcpy(point, data + sizeof(header), OCRE_OCI_ECDSA_SIZE);
	}

	free(data);

	return valid ? 0 : 1;
}

/* Add all the keys of a text. There must be one. */
static int add_keys(struct ocre_oci_keys *keys, const char *name, const char *text, struct ocre_error *error)
{
	const char *next = strstr(text, "-----BEGIN ");
	int rc = next ? 0 : 1;

	for (; !rc && next; next = strstr(next, "-----BEGIN ")) {
		struct ocre_oci_key key;
		const char *start = next + strlen(BEGIN);
		const char *end = strncmp(next, BEGIN, strlen(BEGIN)) ? NULL : strstr(start, END);

		rc = end ? decode_key(start, (size_t)(end - start), key.point) : 1;

		if (rc) {
			break;
		}

		struct ocre_oci_key *all = realloc(keys->keys, (keys->count + 1) * sizeof(*all));

		if (!all) {
			return no_memory(error);
		}

		keys->keys = all;
		key.name = strdup(name);

		if (!key.name) {
			return no_memory(error);
		}

		all[keys->count++] = key;
		next = end;
	}

	if (rc > 0) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "'%s' is not a public key of the type ECDSA P-256", name);
	} else if (rc) {
		no_memory(error);
	}

	return rc ? -1 : 0;
}

static int add_file(struct ocre_oci_keys *keys, const char *dir, const char *name, struct ocre_error *error)
{
	size_t size;
	char *path = ocre_util_path("%s/%s", dir, name);

	if (!path) {
		return no_memory(error);
	}

	char *text = ocre_util_read_file(path, &size);
	const int saved_errno = errno;
	int ret = -1;

	if (text) {
		ret = add_keys(keys, path, text, error);
	} else {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The key '%s' cannot be read: %s", path,
			       strerror(saved_errno));
	}

	free(text);
	free(path);

	return ret;
}

/* A file with another ending, such as the cosign.pub of cosign, is a key too. If something is no key, somebody could
 * think that it is one, and that Ocre refuses the images of others.
 */
static int add_directory(struct ocre_oci_keys *keys, const char *path, struct ocre_error *error)
{
	int ret = 0;
	DIR *dir = opendir(path);

	if (!dir && errno == ENOENT) {
		return 0;
	}

	while (dir && !ret) {
		errno = 0;

		const struct dirent *entry = readdir(dir);

		if (!entry) {
			break;
		}

		ret = *entry->d_name == '.' ? 0 : add_file(keys, path, entry->d_name, error);
	}

	/* A key that is missing here would make Ocre refuse an image, or accept all of them */

	if (!ret && (!dir || errno)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The trusted keys in '%s' cannot be read: %s", path,
			       strerror(errno));
		ret = -1;
	}

	if (dir) {
		closedir(dir);
	}

	return ret;
}

void ocre_oci_keys_require(bool required)
{
	keys_are_required = required;
}

bool ocre_oci_keys_are_required(void)
{
	return keys_are_required;
}

int ocre_oci_keys_read(const char *config_dir, struct ocre_oci_keys *keys, struct ocre_error *error)
{
	*keys = (struct ocre_oci_keys){0};

	char *path = ocre_util_path("%s/trust", config_dir);

	if (!path) {
		return no_memory(error);
	}

	int ret = (*firmware_keys && add_keys(keys, OCRE_OCI_FIRMWARE_KEY, firmware_keys, error)) ||
				  add_directory(keys, path, error)
			  ? -1
			  : 0;

	if (!ret && !keys->count && keys_are_required) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Only signed images are accepted, but there is no key in '%s'",
			       path);
		ret = -1;
	}

	free(path);

	if (ret) {
		ocre_oci_keys_free(keys);
	}

	return ret;
}

void ocre_oci_keys_warn(const char *config_dir)
{
	struct ocre_error error = {0};
	struct ocre_oci_keys keys = {0};

	if (keys_are_required && ocre_oci_keys_read(config_dir, &keys, &error)) {
		LOG_WRN("All images are refused. %s", error.text ? error.text : "There is not enough memory");
	}

	ocre_oci_keys_free(&keys);
	ocre_error_clear(&error);
}

void ocre_oci_keys_free(struct ocre_oci_keys *keys)
{
	for (size_t i = 0; i < keys->count; i++) {
		free(keys->keys[i].name);
	}

	free(keys->keys);
	*keys = (struct ocre_oci_keys){0};
}
