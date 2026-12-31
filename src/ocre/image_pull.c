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
#include <ocre/platform/ecdsa.h>

#include "image.h"
#include "image_pull.h"
#include "oci/load.h"
#include "oci/reference.h"
#include "oci/store.h"
#include "ocre.h"
#include "registry/client.h"
#include "registry/settings.h"
#include "util/config_directory.h"
#include "util/directory.h"

struct ocre_image_pull {
	struct ocre_oci_reference reference;
	struct ocre_registry_options options;
	struct ocre_registry *registry;
	struct ocre_oci_load *load;
	struct ocre_oci_descriptor image;
	char *full_name; /* If the user gave one without a registry */
	char *text;	 /* The document of the image. The registry had to send it to tell the digest. */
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

#ifdef OCRE_PLATFORM_HAS_ECDSA
static int find_signatures(void *arg, const uint8_t *digest, bool needed, size_t *next, char **text, size_t *size,
			   struct ocre_error *error)
{
	const struct ocre_image_pull *pull = arg;

	return ocre_registry_find_signatures(pull->registry, digest, needed, next, text, size, error);
}
#endif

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

/* As ocre_oci_reference_parse(), but also for a name that is not valid */
static bool has_registry(const char *name)
{
	const size_t len = strcspn(name, "/");

	return name[len] && strcspn(name, ".:") < len;
}

int ocre_image_pull_is_possible(const char *workdir, const char *name, struct ocre_error *error)
{
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];
	char *full_name = NULL;

	if (has_registry(name)) {
		return 1;
	}

	/* An image that the user has loaded or named here is the one that the container gets */

	char *images_dir = ocre_util_path("%s/" OCRE_IMAGES_DIR, workdir);

	if (!images_dir) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return -1;
	}

	const int is_here = ocre_oci_store_find_exact(images_dir, name, digest, NULL, error);

	free(images_dir);

	if (is_here) {
		return is_here < 0 ? -1 : 0;
	}

	const int ret = ocre_registry_complete_name(ocre_util_get_config_directory(workdir), name, &full_name, error);

	free(full_name);

	return ret;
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

	const struct ocre_image_source source = {
		.fetch = fetch,
#ifdef OCRE_PLATFORM_HAS_ECDSA
		.find_signatures = find_signatures,
#endif
		.arg = pull,
	};

	if (ocre_registry_complete_name(pull->options.config_dir, name, &pull->full_name, error) < 0) {
		free(pull);
		return NULL;
	}

	name = pull->full_name ? pull->full_name : name;

	if (parse_name(name, &pull->reference, error)) {
		free(pull->full_name);
		free(pull);
		return NULL;
	}

	/* From here, a signal only cancels the download. So there are no unfinished files before. */

	pull->registry = ocre_registry_open(&pull->reference, &pull->options, error);

	/* An image that was asked for by its digest gets no name. It is found by the digest. */

	if (pull->registry) {
		pull->load = ocre_image_load(workdir, pull->reference.digest ? NULL : name, options, &source, error);
	}

	if (!pull->load || ocre_registry_get_image(pull->registry, &pull->image, &pull->text, error) ||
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
	free(pull->full_name);
	free(pull);
	ocre_registry_close(registry);
}

int ocre_image_check_login(const char *workdir, const char *registry, const char *login, struct ocre_error *error)
{
	const struct ocre_registry_options options = {
		.workdir = workdir,
		.config_dir = ocre_util_get_config_directory(workdir),
		.messages = -1,
	};

	if (strchr(registry, '/') || !ocre_oci_reference_is_start(registry)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "'%s' is not the name of a registry, such as ghcr.io",
			       registry);
		return -1;
	}

	return login ? ocre_registry_check_login(registry, login, &options, error) : 0;
}
