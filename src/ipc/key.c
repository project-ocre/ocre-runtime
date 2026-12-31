/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <ocre/ipc/key.h>
#include <ocre/platform/access.h>

/* Zephyr does not have it */
#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif

/* About 50 keys */
#define FILE_MAX 8192

/* The compiler could leave out a memset() before free() */
static void wipe(void *data, size_t len)
{
	volatile char *p = data;

	while (len--) {
		*p++ = 0;
	}
}

static int read_digit(char c)
{
	return c >= '0' && c <= '9'   ? c - '0'
	       : c >= 'a' && c <= 'f' ? c - 'a' + 10
	       : c >= 'A' && c <= 'F' ? c - 'A' + 10
				      : -1;
}

static bool parse_line(const char *line, size_t len, struct ocre_platform_tls_key *key)
{
	static const char allowed[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-";
	const size_t name_len = strspn(line, allowed);

	if (name_len == 0 || name_len > OCRE_PLATFORM_TLS_NAME_MAX || len != name_len + 1 + 2 * sizeof(key->key) ||
	    line[name_len] != ':') {
		return false;
	}

	*key = (struct ocre_platform_tls_key){0};
	memcpy(key->name, line, name_len);

	const char *digits = line + name_len + 1;

	for (size_t i = 0; i < sizeof(key->key); i++) {
		const int high = read_digit(digits[2 * i]);
		const int low = read_digit(digits[2 * i + 1]);

		if (high < 0 || low < 0) {
			return false;
		}

		key->key[i] = high << 4 | low;
	}

	return true;
}

/* The text ends with a zero byte. Returns how many keys with this name it has, or negative if it is not valid. */
static int find_key(const char *path, const char *text, const char *name, struct ocre_platform_tls_key *key,
		    struct ocre_error *error)
{
	int count = 0;
	int number = 1;
	struct ocre_platform_tls_key other;

	for (const char *line = text; *line; number++) {
		const size_t len = strcspn(line, "\n");

		if (len && *line != '#') {
			if (!parse_line(line, len, &other)) {
				ocre_error_set(
					error, OCRE_ERROR_FAILED,
					"Line %d of the key file '%s' is not valid. It has to be NAME:KEY, and the "
					"key has 64 hexadecimal digits",
					number, path);
				count = -1;
				break;
			}

			/* If a name is there twice, the first one counts */

			if (!name || !strcmp(name, other.name)) {
				if (count++ == 0 && key) {
					*key = other;
				}
			}
		}

		line += len + (line[len] == '\n');
	}

	wipe(&other, sizeof(other));

	return count;
}

static ssize_t read_file(const char *path, char *text, struct ocre_error *error)
{
	ssize_t n;
	size_t len = 0;

	const int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to open the key file '%s': %s", path, strerror(errno));
		return -1;
	}

	if (!ocre_platform_is_private(fd)) {
		ocre_error_set(
			error, OCRE_ERROR_FAILED,
			"The key file '%s' is not safe. It has to belong to you or to root, and nobody else may read "
			"it. Try 'chmod 600 %s'",
			path, path);
		close(fd);
		return -1;
	}

	while (len <= FILE_MAX && (n = read(fd, text + len, FILE_MAX + 1 - len)) != 0) {
		if (n < 0 && errno != EINTR) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to read the key file '%s': %s", path,
				       strerror(errno));
			close(fd);
			return -1;
		}

		len += n > 0 ? n : 0;
	}

	close(fd);

	if (len > FILE_MAX || memchr(text, '\0', len)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The key file '%s' is too large, or it is not a text", path);
		return -1;
	}

	return len;
}

void ocre_ipc_key_clear(struct ocre_platform_tls_key *key)
{
	wipe(key, sizeof(*key));
}

int ocre_ipc_key_read(const char *path, const char *name, struct ocre_platform_tls_key *key, struct ocre_error *error)
{
	int count = -1;

	if (key) {
		*key = (struct ocre_platform_tls_key){0};
	}

	/* It ends with a zero byte. Not with stdio, which would have its own copy. */

	char *text = calloc(1, FILE_MAX + 2);
	if (!text) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return -1;
	}

	const ssize_t len = read_file(path, text, error);

	if (len >= 0) {
		text[len] = '\0';
		count = find_key(path, text, name, key, error);
	}

	wipe(text, FILE_MAX + 2);
	free(text);

	if (count > 1 && !name && key) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The key file '%s' has more than one key", path);
		wipe(key, sizeof(*key));
		return -1;
	}

	if (count == 0 && !name) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The key file '%s' has no key", path);
		return -1;
	}

	return count < 0 ? -1 : count == 0;
}

int ocre_ipc_key_check(const char *path, const struct ocre_platform_tls_key *key, struct ocre_error *error)
{
	struct ocre_platform_tls_key current = {0};
	int rc = key->name[0] != '\0' ? ocre_ipc_key_read(path, key->name, &current, error) : 1;

	if (!rc && memcmp(key->key, current.key, sizeof(current.key)) != 0) {
		rc = 1;
	}

	wipe(&current, sizeof(current));

	return rc;
}
