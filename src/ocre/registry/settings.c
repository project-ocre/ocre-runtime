/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/error.h>

#include "../oci/reference.h"
#include "../oci/text.h"
#include "../util/directory.h"
#include "../util/file.h"
#include "settings.h"

/* The one for the names without a registry. Both are NULL if there is none. */
struct default_registry {
	char *host;
	char *path; /* What comes before the name of the image, or NULL */
};

static int no_memory(struct ocre_error *error)
{
	ocre_error_set(error, OCRE_ERROR_FAILED, "There is not enough memory");

	return -1;
}

/* Certificates of several files are only one text */
static int add_certificates(struct ocre_registry_settings *settings, const char *path, struct ocre_error *error)
{
	size_t len;
	char *text = ocre_util_read_file(path, &len);

	if (!text) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to read the certificates '%s': %s", path,
			       strerror(errno));
		return -1;
	}

	char *all = settings->certificates ? ocre_util_path("%s\n%s", settings->certificates, text) : strdup(text);

	free(text);

	if (!all) {
		return no_memory(error);
	}

	free(settings->certificates);
	settings->certificates = all;

	return 0;
}

static int set_mirror(struct ocre_registry_settings *settings, const char *mirror, struct ocre_error *error)
{
	free(settings->mirror);
	settings->mirror = strdup(mirror);

	return settings->mirror ? 0 : no_memory(error);
}

/* Only one registry can have this */
static int set_default(struct default_registry *chosen, const char *host, const char *path, struct ocre_error *error)
{
	if (chosen->host) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Both '%s' and '%s' are the default registry", chosen->host,
			       host);
		return -1;
	}

	chosen->host = strdup(host);
	chosen->path = path ? strdup(path) : NULL;

	return chosen->host && (chosen->path || !path) ? 0 : no_memory(error);
}

/* The path must also be valid behind the name of the registry */
static bool is_default_path(const char *host, const char *path)
{
	char *start = ocre_util_path("%s/%s", host, path);
	const bool ret = start && *path && ocre_oci_reference_is_start(start);

	free(start);

	return ret;
}

/* Read the options of one line. If it is for another registry, settings is NULL, and they are only checked. Returns 1
 * if one is not valid.
 */
static int read_options(char *text, const char *host, struct ocre_registry_settings *settings,
			struct default_registry *chosen, struct ocre_error *error)
{
	int ret = 0;

	do {
		char delimiter;
		const char *name = ocre_oci_cut(&text, "=,", &delimiter);
		const char *value = delimiter == '=' ? ocre_oci_cut(&text, ",", &delimiter) : NULL;

		if (!strcmp(name, "ca") && value && *value) {
			ret = settings ? add_certificates(settings, value, error) : 0;
		} else if (!strcmp(name, "mirror") && value && ocre_oci_reference_is_start(value)) {
			ret = settings ? set_mirror(settings, value, error) : 0;
		} else if (!strcmp(name, "plain-http") && !value) {
			if (settings) {
				settings->plain_http = true;
			}
		} else if (!strcmp(name, "default") && (!value || is_default_path(host, value))) {
			ret = set_default(chosen, host, value, error);
		} else {
			ret = 1;
		}
	} while (!ret && text);

	return ret;
}

static int read_line(char *line, const char *host, struct ocre_registry_settings *settings,
		     struct default_registry *chosen, struct ocre_error *error)
{
	char delimiter;
	const char *name = ocre_oci_cut(&line, "=", &delimiter);

	if (!line || strchr(name, '/') || !ocre_oci_reference_is_start(name)) {
		return 1;
	}

	return read_options(line, name, host && !strcmp(name, host) ? settings : NULL, chosen, error);
}

static int read_lines(char *text, const char *path, const char *host, struct ocre_registry_settings *settings,
		      struct default_registry *chosen, struct ocre_error *error)
{
	for (int number = 1; text; number++) {
		char *line = text;

		text = strchr(text, '\n');

		if (text) {
			*text++ = '\0';
		}

		line[strcspn(line, "\r")] = '\0';
		line += strspn(line, " \t");

		if (!*line || *line == '#') {
			continue;
		}

		char *copy = strdup(line);

		if (!copy) {
			return no_memory(error);
		}

		const int ret = read_line(copy, host, settings, chosen, error);

		free(copy);

		if (ret > 0) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Line %d of '%s' is not valid: '%s'", number, path,
				       line);
		}

		if (ret) {
			return -1;
		}
	}

	return 0;
}

#ifdef __linux__
/* Podman and Docker read this file too. Without it, or if this user cannot read it, nothing happens. */
static int read_podman_certificates(const char *host, struct ocre_registry_settings *settings, struct ocre_error *error)
{
	int ret = 0;
	size_t len;
	char *path = ocre_util_path("/etc/containers/certs.d/%s/ca.crt", host);

	if (!path) {
		return no_memory(error);
	}

	char *text = ocre_util_read_file(path, &len);

	if (text) {
		ret = add_certificates(settings, path, error);
	}

	free(text);
	free(path);

	return ret;
}
#endif

/* The host and the settings can be NULL */
static int read_settings(const char *config_dir, const char *host, struct ocre_registry_settings *settings,
			 struct default_registry *chosen, struct ocre_error *error)
{
	int ret = 0;
	size_t len;

	char *path = ocre_util_path("%s/registries", config_dir);

	if (!path) {
		return no_memory(error);
	}

	char *text = ocre_util_read_file(path, &len);

	if (text) {
		ret = read_lines(text, path, host, settings, chosen, error);
	} else if (errno != ENOENT) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to read '%s': %s", path, strerror(errno));
		ret = -1;
	}

	free(text);
	free(path);

	return ret;
}

static void clear_default(struct default_registry *chosen)
{
	free(chosen->host);
	free(chosen->path);
}

int ocre_registry_settings_read(const char *config_dir, const char *host, struct ocre_registry_settings *settings,
				struct ocre_error *error)
{
	struct default_registry chosen = {0};

	*settings = (struct ocre_registry_settings){0};

	int ret = read_settings(config_dir, host, settings, &chosen, error);

	clear_default(&chosen);

#ifdef __linux__
	ret = ret ? ret : read_podman_certificates(host, settings, error);
#endif

	return ret;
}

static bool can_be_completed(const char *name)
{
	struct ocre_oci_reference reference;

	/* Podman gives "localhost/" to what it builds, so no registry has it */

	if (!strncmp(name, "sha256:", strlen("sha256:")) || !strncmp(name, "localhost/", strlen("localhost/")) ||
	    ocre_oci_reference_parse(name, &reference, NULL)) {
		return false;
	}

	const bool ret = !reference.host;

	ocre_oci_reference_free(&reference);

	return ret;
}

int ocre_registry_complete_name(const char *config_dir, const char *name, char **full_name, struct ocre_error *error)
{
	struct default_registry chosen = {0};
	int ret = 0;

	*full_name = NULL;

	if (!can_be_completed(name)) {
		return 0;
	}

	if (read_settings(config_dir, NULL, NULL, &chosen, error)) {
		ret = -1;
	} else if (chosen.host) {
		/* Docker Hub has the images without a user there, and Docker adds it too */

		const char *path = chosen.path			      ? chosen.path
				   : strcmp(chosen.host, "docker.io") ? NULL
				   : strchr(name, '/')		      ? NULL
								      : "library";

		*full_name = ocre_util_path("%s/%s%s%s", chosen.host, path ? path : "", path ? "/" : "", name);
		ret = *full_name ? 1 : no_memory(error);
	}

	clear_default(&chosen);

	return ret;
}

void ocre_registry_settings_clear(struct ocre_registry_settings *settings)
{
	free(settings->certificates);
	free(settings->mirror);
	*settings = (struct ocre_registry_settings){0};
}
