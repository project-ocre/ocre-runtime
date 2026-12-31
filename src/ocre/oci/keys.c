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

/* In base64, without the ends of the lines. A key of the type P-521 has 212 characters. */
#define MAX_KEY_TEXT 256

/* The types that this build accepts, and the first one of them */
#if defined(CONFIG_OCRE_SIGNATURE_P384) && defined(CONFIG_OCRE_SIGNATURE_P521)
#define TYPES	   "P-384 or P-521"
#define FIRST_TYPE "P-384"
#elif defined(CONFIG_OCRE_SIGNATURE_P384)
#define TYPES	   "P-384"
#define FIRST_TYPE "P-384"
#else
#define TYPES	   "P-521"
#define FIRST_TYPE "P-521"
#endif

/* What is before the point of a public key: the type ECDSA, the curve, and the size of the point */

static const uint8_t header_p256[] = {0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01,
				      0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00};
static const uint8_t header_p384[] = {0x30, 0x76, 0x30, 0x10, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02,
				      0x01, 0x06, 0x05, 0x2b, 0x81, 0x04, 0x00, 0x22, 0x03, 0x62, 0x00};
static const uint8_t header_p521[] = {0x30, 0x81, 0x9b, 0x30, 0x10, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02,
				      0x01, 0x06, 0x05, 0x2b, 0x81, 0x04, 0x00, 0x23, 0x03, 0x81, 0x86, 0x00};

/* What a text can be */
enum key_result {
	KEY_RIGHT,
	KEY_WRONG,
	KEY_P256, /* A key of a type that is not accepted */
	KEY_P384, /* This one and the next one are only the results if the firmware does not have them */
	KEY_P521,
	KEY_NO_MEMORY,
};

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

static bool starts_with(const uint8_t *data, size_t size, const uint8_t *header, size_t header_size)
{
	return size > header_size && !memcmp(data, header, header_size);
}

/* The data is a key in the DER format */
static enum key_result read_key(const uint8_t *data, size_t size, struct ocre_oci_key *key)
{
	size_t header_size = sizeof(header_p384);
	enum key_result other = KEY_P384;

	key->curve = OCRE_PLATFORM_ECDSA_P384;

	if (starts_with(data, size, header_p256, sizeof(header_p256))) {
		return KEY_P256;
	}

	if (starts_with(data, size, header_p521, sizeof(header_p521))) {
		header_size = sizeof(header_p521);
		other = KEY_P521;
		key->curve = OCRE_PLATFORM_ECDSA_P521;
	} else if (!starts_with(data, size, header_p384, sizeof(header_p384))) {
		return KEY_WRONG;
	}

	const size_t number_size = ocre_platform_ecdsa_get_size(key->curve);

	if (!number_size) {
		return other;
	}

	if (size != header_size + 1 + 2 * number_size) {
		return KEY_WRONG;
	}

	memcpy(key->point, data + header_size, size - header_size);

	switch (ocre_platform_ecdsa_check_key(key->curve, key->point)) {
		case OCRE_PLATFORM_ECDSA_RIGHT:
			return KEY_RIGHT;
		case OCRE_PLATFORM_ECDSA_WRONG:
			return KEY_WRONG;
		default:
			return KEY_NO_MEMORY;
	}
}

static enum key_result decode_key(const char *text, size_t size, struct ocre_oci_key *key)
{
	char packed[MAX_KEY_TEXT];
	size_t count = 0;

	for (size_t i = 0; i < size; i++) {
		if (strchr(" \t\r\n", text[i])) {
			continue;
		}

		if (count == sizeof(packed)) {
			return KEY_WRONG;
		}

		packed[count++] = text[i];
	}

	errno = 0;

	uint8_t *data = ocre_util_base64_decode(packed, count, &size);

	if (!data) {
		return errno == ENOMEM ? KEY_NO_MEMORY : KEY_WRONG;
	}

	const enum key_result result = read_key(data, size, key);

	free(data);

	return result;
}

static int explain(enum key_result result, const char *name, struct ocre_error *error)
{
	switch (result) {
		case KEY_NO_MEMORY:
			/* The library for the check can also have another problem, but it does not tell */

			ocre_error_set(error, OCRE_ERROR_FAILED,
				       "'%s' cannot be checked. Probably there is not enough memory", name);
			return -1;
		case KEY_WRONG:
			ocre_error_set(error, OCRE_ERROR_FAILED, "'%s' is not a public key of the type ECDSA " TYPES,
				       name);
			return -1;
		default:
			ocre_error_set(error, OCRE_ERROR_FAILED,
				       "'%s' is a key of the type ECDSA %s, which this Ocre does not accept. Use one "
				       "of the type " TYPES
				       ": openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:" FIRST_TYPE
				       " -pkeyopt ec_param_enc:named_curve -aes256 -out release.key",
				       name,
				       result == KEY_P256   ? "P-256"
				       : result == KEY_P384 ? "P-384"
							    : "P-521");
			return -1;
	}
}

/* Add all the keys of a text. There must be one. */
static int add_keys(struct ocre_oci_keys *keys, const char *name, const char *text, struct ocre_error *error)
{
	const char *next = strstr(text, "-----BEGIN ");

	if (!next) {
		return explain(KEY_WRONG, name, error);
	}

	for (; next; next = strstr(next, "-----BEGIN ")) {
		struct ocre_oci_key key = {0};
		const char *start = next + strlen(BEGIN);
		const char *end = strncmp(next, BEGIN, strlen(BEGIN)) ? NULL : strstr(start, END);

		const enum key_result result = end ? decode_key(start, (size_t)(end - start), &key) : KEY_WRONG;

		if (result != KEY_RIGHT) {
			return explain(result, name, error);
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

	return 0;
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
