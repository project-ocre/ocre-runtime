/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <ocre/ocre.h>

#include "image.h"
#include "image_pull.h"
#include "oci/load.h"
#include "oci/reference.h"
#include "registry/client.h"
#include "registry/login.h"
#include "util/config_directory.h"
#include "util/directory.h"

struct ocre_image_pull {
	struct ocre_oci_reference reference;
	struct ocre_registry_options options;
	struct ocre_registry *registry;
	struct ocre_oci_load *load;
	struct ocre_oci_descriptor image;
	char *text; /* The document of the image. The registry had to send it to tell the digest. */
};

static int fetch(void *arg, const struct ocre_oci_descriptor *part, int fd, struct ocre_error *error)
{
	const struct ocre_image_pull *pull = arg;

	if (memcmp(part->digest, pull->image.digest, sizeof(part->digest))) {
		return ocre_registry_get_part(pull->registry, part, fd, error);
	}

	for (size_t done = 0; done < pull->image.size;) {
		const ssize_t written = write(fd, pull->text + done, (size_t)pull->image.size - done);

		if (written <= 0) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "The image cannot be stored: %s",
				       strerror(written ? errno : ENOSPC));
			return -1;
		}

		done += (size_t)written;
	}

	return 0;
}

static int find_signatures(void *arg, const uint8_t *digest, bool needed, char **text, size_t *size,
			   struct ocre_error *error)
{
	const struct ocre_image_pull *pull = arg;

	return ocre_registry_find_signatures(pull->registry, digest, needed, text, size, error);
}

static int parse_name(const char *name, struct ocre_oci_reference *reference, struct ocre_error *error)
{
	if (strstr(name, "://")) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "'%s' is a URL, not the name of an image. To load a file from there: ocre load %s", name,
			       name);
		return -1;
	}

	if (ocre_oci_reference_parse(name, reference, error)) {
		return -1;
	}

	if (!reference->host) {
		ocre_error_set(error, OCRE_ERROR_NOT_FOUND,
			       "There is no local image '%s'. To download one, give the full name, such as "
			       "ghcr.io/user/hello:1.0",
			       name);
		ocre_oci_reference_free(reference);
		return -1;
	}

	return 0;
}

struct ocre_image_pull *ocre_image_pull_start(const char *workdir, const char *name, int messages_fd,
					      const struct ocre_image_options *options, struct ocre_error *error)
{
	struct ocre_image_pull *pull = calloc(1, sizeof(*pull));

	if (!pull) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return NULL;
	}

	pull->options = (struct ocre_registry_options){
		.workdir = workdir,
		.config_dir = ocre_util_get_config_directory(workdir),
		.plain_http = options && options->plain_http,
		.messages = messages_fd,
		.warning = options ? options->warning : NULL,
		.arg = options ? options->arg : NULL,
	};

	const struct ocre_image_source source = {.fetch = fetch, .find_signatures = find_signatures, .arg = pull};

	if (parse_name(name, &pull->reference, error)) {
		free(pull);
		return NULL;
	}

	/* An image that was asked for by its digest gets no name. It is found by the digest. */

	pull->load = ocre_image_load(workdir, pull->reference.digest ? NULL : name, options, &source, error);

	if (pull->load) {
		pull->registry = ocre_registry_open(&pull->reference, &pull->options, error);
	}

	if (!pull->registry || ocre_registry_get_image(pull->registry, &pull->image, &pull->text, error) ||
	    ocre_oci_load_fetch(pull->load, &pull->image, error)) {
		ocre_image_pull_end(pull);
		return NULL;
	}

	return pull;
}

struct ocre_oci_load *ocre_image_pull_get_load(const struct ocre_image_pull *pull)
{
	return pull->load;
}

void ocre_image_pull_end(struct ocre_image_pull *pull)
{
	if (!pull) {
		return;
	}

	/* The registry is the last one: after it, a signal can end the process */

	struct ocre_registry *registry = pull->registry;

	ocre_oci_load_destroy(pull->load);
	free(pull->text);

	/* It does not use the reference and the options anymore when it is closed */

	ocre_oci_reference_free(&pull->reference);
	free(pull);
	ocre_registry_close(registry);
}

int ocre_image_login(const char *workdir, const char *registry, const char *login, struct ocre_error *error)
{
	struct ocre_oci_reference reference;
	const struct ocre_registry_options options = {
		.workdir = workdir,
		.config_dir = ocre_util_get_config_directory(workdir),
		.messages = -1,
	};
	char *name = ocre_util_path("%s/a/a", registry);

	if (!name) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return -1;
	}

	/* The name of a registry is only a part of the one of an image, so check it there */

	const bool valid = !ocre_oci_reference_parse(name, &reference, NULL) && reference.host &&
			   !strcmp(reference.host, registry);

	free(name);

	if (!valid) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "'%s' is not the name of a registry, such as ghcr.io",
			       registry);
	}

	ocre_oci_reference_free(&reference);

	if (!valid || (login && ocre_registry_check_login(registry, login, &options, error))) {
		return -1;
	}

	return ocre_registry_login_save(workdir, registry, login, error);
}
