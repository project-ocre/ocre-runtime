/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/error.h>
#include <ocre/platform/config.h>
#include <ocre/platform/log.h>

#include "container_config.h"
#include "container_files.h"
#include "container_image.h"
#include "image.h"
#include "oci/digest.h"
#include "oci/files.h"
#include "oci/keys.h"
#include "oci/program.h"
#include "oci/reference.h"
#include "oci/settings.h"
#include "oci/signature.h"
#include "oci/store.h"
#include "ocre.h"
#include "registry/settings.h"
#include "util/config_directory.h"
#include "util/directory.h"
#include "util/string_array.h"

LOG_MODULE_REGISTER(container_image, CONFIG_OCRE_LOG_LEVEL);

/* The directory of an image has the name of its digest, with another character in the middle, because not all the file
 * systems allow a ':'
 */
#define ALGORITHM_SIZE strlen("sha256")

/* No registry has it, because the name does not say which one */
static bool is_local_name(const char *text)
{
	struct ocre_oci_reference reference;

	if (!strncmp(text, "sha256:", strlen("sha256:")) || ocre_oci_reference_parse(text, &reference, NULL)) {
		return false;
	}

	const bool local = !reference.host && !reference.digest;

	ocre_oci_reference_free(&reference);

	return local;
}

/* Everything is accepted, unless the trusted keys are required */
static int check_signature(const char *workdir, const char *images_dir, const char *dir, const uint8_t *digest,
			   struct ocre_error *error)
{
	struct ocre_oci_keys keys;
	struct ocre_oci_signatures signatures = {0};
	int ret = 0;

	if (!ocre_oci_keys_are_required()) {
		return 0;
	}

	if (ocre_oci_keys_read(ocre_util_get_config_directory(workdir), &keys, error)) {
		return -1;
	}

	if (ocre_oci_signatures_read(images_dir, dir, &signatures)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The signature of the image cannot be read: %s",
			       strerror(errno));
		ret = -1;
	} else {
		const enum ocre_oci_signature_result result =
			ocre_oci_signatures_check(&signatures, digest, &keys, NULL);

		ret = result == OCRE_OCI_SIGNED ? 0 : ocre_oci_signature_explain(result, error);
	}

	ocre_oci_signatures_free(&signatures);
	ocre_oci_keys_free(&keys);

	return ret;
}

char *ocre_container_image_find(const char *context_workdir, const char *text, struct ocre_error *error)
{
	uint8_t bytes[OCRE_OCI_DIGEST_SIZE];
	char dir[OCRE_OCI_IMAGE_DIR_SIZE];

	if (!text) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no name of an image");
		return NULL;
	}

	char *images_dir = ocre_util_path("%s/" OCRE_IMAGES_DIR, context_workdir);

	if (!images_dir) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return NULL;
	}

	struct ocre_error problem = {0};
	const int rc = ocre_image_find(context_workdir, images_dir, text, bytes, NULL, &problem);

	if (rc) {
		char *full_name = NULL;

		/* With a default registry, the text already has the name that is missing */

		if (problem.code == OCRE_ERROR_NOT_FOUND && is_local_name(text) &&
		    ocre_registry_complete_name(ocre_util_get_config_directory(context_workdir), text, &full_name,
						NULL) <= 0) {
			const char *last = strrchr(text, '/');

			ocre_error_set(error, OCRE_ERROR_NOT_FOUND,
				       "There is no local image '%s'. To download one, give the full name, such as "
				       "ghcr.io/user/%s",
				       text, last ? last + 1 : text);
		} else {
			ocre_error_set(error, problem.code, "%s", problem.text);
		}

		ocre_error_clear(&problem);
		free(full_name);
		free(images_dir);

		return NULL;
	}

	ocre_oci_store_get_dir(bytes, dir);

	/* It was checked when it was loaded, but a key can be there since then, or not anymore */

	const bool accepted = !check_signature(context_workdir, images_dir, dir, bytes, error);

	free(images_dir);

	if (!accepted) {
		return NULL;
	}

	dir[ALGORITHM_SIZE] = ':';

	char *digest = strdup(dir);

	if (!digest) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
	}

	return digest;
}

int ocre_container_image_check(const struct ocre_container_config *config)
{
	uint8_t bytes[OCRE_OCI_DIGEST_SIZE];
	struct ocre_oci_reference reference;

	/* The start of a digest has the form of a name too */

	if (!config->image || ocre_oci_reference_parse(config->image, &reference, NULL)) {
		return -1;
	}

	ocre_oci_reference_free(&reference);

	return !config->image_digest || ocre_oci_digest_parse(config->image_digest, bytes) ? 1 : 0;
}

static bool has_text(char *const *list)
{
	return list && list[0];
}

/* Another program of the image, which the first argument has */
static int choose_program(const char *images_dir, struct ocre_container_image *image, struct ocre_error *error)
{
	int ret = -1;
	struct ocre_image_files *opened = NULL;
	struct ocre_oci_info *info = &image->info;
	char *layer_path = NULL;
	char *layer = NULL;
	char *path = ocre_oci_program_get_path(info->workdir, image->arguments[0], error);

	if (!path) {
		return -1;
	}

	if (!strcmp(path, info->program)) {
		free(path);
		return 0;
	}

	/* An image with only its program has no table, but the message needs one */

	if (!image->files) {
		opened = ocre_container_files_open(images_dir, info, error);
		if (!opened) {
			goto finish;
		}
	}

	const struct ocre_oci_file *file =
		ocre_oci_program_find(ocre_container_files_get_table(opened ? opened : image->files), path, error);

	if (!file) {
		goto finish;
	}

	layer = strdup(info->layers[file->layer]);
	layer_path = layer ? ocre_util_path("%s/layers/%s", images_dir, layer) : NULL;

	if (!layer_path) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		goto finish;
	}

	if (ocre_oci_program_read(layer_path, file->offset, file->size, path, info->platform, error)) {
		goto finish;
	}

	info->program_offset = file->offset;
	info->program_size = file->size;
	free(info->program_layer);
	info->program_layer = layer;
	layer = NULL;
	free(info->program);
	info->program = path;
	path = NULL;
	ret = 0;

finish:
	ocre_container_files_close(opened);
	free(layer_path);
	free(layer);
	free(path);

	return ret;
}

int ocre_container_image_open(const char *context_workdir, const struct ocre_container_config *config,
			      struct ocre_container_image *image, struct ocre_error *error)
{
	int ret = -1;
	uint8_t bytes[OCRE_OCI_DIGEST_SIZE];
	char dir[OCRE_OCI_IMAGE_DIR_SIZE];

	memset(image, 0, sizeof(*image));

	if (ocre_container_image_check(config) || ocre_oci_digest_parse(config->image_digest, bytes)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The settings of the container do not have a valid image");
		return -1;
	}

	ocre_oci_store_get_dir(bytes, dir);

	char *images_dir = ocre_util_path("%s/" OCRE_IMAGES_DIR, context_workdir);

	if (!images_dir) {
		goto no_memory;
	}

	if (ocre_oci_store_read_info(images_dir, dir, &image->info)) {
		const int saved_errno = errno;

		LOG_ERR("Failed to read image '%s' in '%s': errno=%d", dir, images_dir, saved_errno);

		if (saved_errno == ENOENT) {
			ocre_error_set(error, OCRE_ERROR_NOT_FOUND, "The image '%s' is not here anymore",
				       config->image);
		} else {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to read the image '%s': %s", config->image,
				       strerror(saved_errno));
		}

		goto finish;
	}

	image->arguments = ocre_oci_arguments(&image->info, config->image, config->entrypoint,
					      (const char *const *)config->argv, error);
	if (!image->arguments) {
		goto finish;
	}

	image->environment = ocre_oci_environment(&image->info, (const char *const *)config->envp, error);
	if (!image->environment) {
		goto finish;
	}

	if (image->info.others) {
		image->files = ocre_container_files_open(images_dir, &image->info, error);
		if (!image->files) {
			goto finish;
		}
	}

	/* The program of the image was checked when the image was loaded */

	if (image->info.program && (config->entrypoint || !has_text(image->info.entrypoint)) &&
	    choose_program(images_dir, image, error)) {
		goto finish;
	}

	image->path = ocre_util_path("%s/layers/%s", images_dir, image->info.program_layer);
	if (!image->path) {
		goto no_memory;
	}

	ret = 0;
	goto finish;

no_memory:
	ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");

finish:
	free(images_dir);

	return ret;
}

void ocre_container_image_clear(struct ocre_container_image *image)
{
	ocre_oci_info_clear(&image->info);
	free(image->path);
	ocre_util_string_array_free(image->arguments);
	ocre_util_string_array_free(image->environment);
	ocre_container_files_close(image->files);
	memset(image, 0, sizeof(*image));
}
