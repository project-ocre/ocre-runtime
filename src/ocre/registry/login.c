/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/error.h>

#include "../oci/json.h"
#include "../util/base64.h"
#include "../util/directory.h"
#include "../util/file.h"
#include "login.h"

#define FILE_NAME "auth.json"

/* The file, and the object with the registries in it */
struct logins {
	char *text;
	struct ocre_oci_json registries;
};

/* Copy a string of the file. Returns NULL if there is not enough memory, or if it is something else. */
static char *copy_string(const struct ocre_oci_json *string)
{
	char *text = string->type == OCRE_OCI_JSON_STRING ? malloc(string->size + 1) : NULL;

	if (text && ocre_oci_json_copy(string, text)) {
		free(text);
		text = NULL;
	}

	return text;
}

/* Returns 0 on success, also if the file does not exist. Then there are no registries. */
static int read_logins(const char *path, struct logins *logins)
{
	size_t size;
	struct ocre_oci_json file;

	*logins = (struct logins){0};
	logins->text = ocre_util_read_file(path, &size);

	if (!logins->text) {
		return errno == ENOENT ? 0 : -1;
	}

	if (ocre_oci_json_parse(logins->text, size, &file) ||
	    ocre_oci_json_get(&file, "auths", &logins->registries) < 0 ||
	    (logins->registries.text && logins->registries.type != OCRE_OCI_JSON_OBJECT)) {
		errno = EINVAL;
		return -1;
	}

	return 0;
}

/* Why read_logins() has failed */
static const char *explain(void)
{
	return errno == EINVAL ? "it is not valid" : strerror(errno);
}

static bool next_login(const struct logins *logins, struct ocre_oci_json_position *position, char **name,
		       struct ocre_oci_json *value)
{
	struct ocre_oci_json key;

	if (!logins->registries.text || !ocre_oci_json_next(&logins->registries, position, &key, value)) {
		return false;
	}

	*name = copy_string(&key);

	return true;
}

/* Docker writes "https://index.docker.io/v1/" for docker.io, and older versions of it a URL for all of them. Podman can
 * have a login for only a part of a registry, such as quay.io/user, which is something else.
 */
static bool is_for_host(const char *name, const char *host)
{
	const char *scheme = strstr(name, "://");
	const char *start = scheme ? scheme + strlen("://") : name;
	const size_t len = strcspn(start, "/");
	const char *path = start + len;

	if (*path && strcmp(path, "/") && strcmp(path, "/v1/") && strcmp(path, "/v2/")) {
		return false;
	}

	return (len == strlen(host) && !strncmp(start, host, len)) ||
	       (!strcmp(host, "docker.io") && len == strlen("index.docker.io") &&
		!strncmp(start, "index.docker.io", len));
}

/* It goes into a header of a request, so there must be nothing else in it */
static bool is_base64(const char *text)
{
	size_t size;
	uint8_t *data = ocre_util_base64_decode(text, strlen(text), &size);

	free(data);

	return data && size;
}

static char *find_in_file(const char *path, const char *host, struct ocre_error *problem)
{
	char *login = NULL;
	char *name;
	struct logins logins;
	struct ocre_oci_json value;
	struct ocre_oci_json auth;
	struct ocre_oci_json_position position = {0};

	if (!path) {
		ocre_error_set(problem, OCRE_ERROR_FAILED, "There is not enough memory for the logins");
		return NULL;
	}

	if (!read_logins(path, &logins)) {
		while (!login && next_login(&logins, &position, &name, &value)) {
			if (name && is_for_host(name, host) && value.type == OCRE_OCI_JSON_OBJECT &&
			    ocre_oci_json_get(&value, "auth", &auth) > 0) {
				login = copy_string(&auth);

				if (login && !is_base64(login)) {
					free(login);
					login = NULL;
				}
			}

			free(name);
		}
	} else if (errno != ENOTDIR) {
		/* Without its directory, there is no file */

		ocre_error_set(problem, OCRE_ERROR_FAILED, "The logins in '%s' are not used: %s", path, explain());
	}

	free(logins.text);

	return login;
}

char *ocre_registry_login_find(const char *workdir, const char *host, struct ocre_error *problem)
{
	char *path = ocre_util_path("%s/" FILE_NAME, workdir);
	char *login = find_in_file(path, host, problem);

	free(path);

#ifdef __linux__
	static const struct {
		const char *variable;
		const char *path;
	} others[] = {
		{"XDG_RUNTIME_DIR", "containers/auth.json"},
		{"HOME", ".docker/config.json"},
	};

	for (size_t i = 0; i < sizeof(others) / sizeof(others[0]) && !login; i++) {
		const char *directory = getenv(others[i].variable);

		if (directory && *directory) {
			path = ocre_util_path("%s/%s", directory, others[i].path);
			login = find_in_file(path, host, problem);
			free(path);
		}
	}
#endif

	return login;
}

char *ocre_registry_login_encode(const char *user, const char *password)
{
	char *text = ocre_util_path("%s:%s", user, password);
	char *login = text ? ocre_util_base64_encode(text, strlen(text)) : NULL;

	free(text);

	return login;
}

/* Add a registry to the text of the new file. Its name has no characters that JSON does not allow. */
static int add_login(char **text, const char *name, const char *login)
{
	char *longer = ocre_util_path("%s%s\"%s\":{\"auth\":\"%s\"}", *text, **text ? "," : "", name, login);

	if (!longer) {
		return -1;
	}

	free(*text);
	*text = longer;

	return 0;
}

/* Everything except the one of this registry. What only Docker and Podman need is lost, but this file is ours. Returns
 * negative if there is not enough memory.
 */
static int copy_others(const struct logins *logins, const char *host, char **text, bool *found)
{
	int ret = 0;
	char *name;
	struct ocre_oci_json value;
	struct ocre_oci_json auth;
	struct ocre_oci_json_position position = {0};

	while (!ret && next_login(logins, &position, &name, &value)) {
		if (!name) {
			ret = -1;
		} else if (is_for_host(name, host)) {
			*found = true;
		} else if (value.type == OCRE_OCI_JSON_OBJECT && ocre_oci_json_get(&value, "auth", &auth) > 0 &&
			   !strpbrk(name, "\"\\\n")) {
			char *login = copy_string(&auth);

			ret = !login ? -1 : is_base64(login) ? add_login(text, name, login) : 0;
			free(login);
		}

		free(name);
	}

	return ret;
}

int ocre_registry_login_save(const char *workdir, const char *host, const char *login, struct ocre_error *error)
{
	int ret = -1;
	bool found = false;
	struct logins logins = {0};
	char *path = ocre_util_path("%s/" FILE_NAME, workdir);
	char *entries = strdup("");
	char *text = NULL;

	if (!path || !entries) {
		goto no_memory;
	}

	if (read_logins(path, &logins)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to read '%s': %s", path, explain());
		goto finish;
	}

	if (copy_others(&logins, host, &entries, &found) || (login && add_login(&entries, host, login))) {
		goto no_memory;
	}

	if (!login && !found) {
		ocre_error_set(error, OCRE_ERROR_NOT_FOUND, "There is no login for '%s'", host);
		goto finish;
	}

	text = ocre_util_path("{\"auths\":{%s}}\n", entries);
	if (!text) {
		goto no_memory;
	}

	ret = ocre_util_replace_file(workdir, FILE_NAME, text, strlen(text));

	if (ret) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to write '%s': %s", path, strerror(errno));
	}

	goto finish;

no_memory:
	ocre_error_set(error, OCRE_ERROR_FAILED, "There is not enough memory");

finish:
	free(logins.text);
	free(entries);
	free(text);
	free(path);

	return ret;
}
