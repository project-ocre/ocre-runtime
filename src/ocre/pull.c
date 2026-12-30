/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <pthread.h>
#include <stdlib.h>

#include <ocre/ocre.h>

#include "context.h"
#include "image.h"
#include "image_download.h"
#include "image_pull.h"
#include "registry/login.h"
#include "oci/load.h"

/* For the file with the logins. No other process can use the working directory of a context. */
static pthread_mutex_t logins_mutex = PTHREAD_MUTEX_INITIALIZER;

int ocre_context_download_image(struct ocre_context *context, const char *url, const char *name, int messages_fd,
				const struct ocre_image_options *options, struct ocre_error *error)
{
	int ret = -1;

	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!context || !url) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no context or no URL");
		return -1;
	}

	struct ocre_oci_load *load =
		ocre_image_load(ocre_context_get_working_directory(context), name, options, NULL, error);

	if (load && !ocre_image_download(&load, url, messages_fd, error)) {
		ret = ocre_context_store_images(context, load, error);
	}

	ocre_oci_load_destroy(load);

	return ret;
}

int ocre_context_pull_image(struct ocre_context *context, const char *name, int messages_fd,
			    const struct ocre_image_options *options, struct ocre_error *error)
{
	int ret = -1;

	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!context || !name) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no context or no name");
		return -1;
	}

	if (options && options->if_registry) {
		const int possible =
			ocre_image_pull_is_possible(ocre_context_get_working_directory(context), name, error);

		if (possible <= 0) {
			return possible;
		}
	}

	struct ocre_image_pull *pull =
		ocre_image_pull_start(ocre_context_get_working_directory(context), name, messages_fd, options, error);

	if (pull) {
		ret = ocre_context_store_images(context, ocre_image_pull_get_load(pull), error);
	}

	ocre_image_pull_end(pull);

	return ret;
}

int ocre_context_login(struct ocre_context *context, const char *registry, const char *user, const char *password,
		       struct ocre_error *error)
{
	char *login = NULL;

	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!context || !registry || (user && !password)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no context, no registry or no password");
		return -1;
	}

	if (user && !(login = ocre_registry_login_encode(user, password))) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return -1;
	}

	const char *workdir = ocre_context_get_working_directory(context);
	int ret = ocre_image_check_login(workdir, registry, login, error);

	if (!ret) {
		pthread_mutex_lock(&logins_mutex);
		ret = ocre_registry_login_save(workdir, registry, login, error);
		pthread_mutex_unlock(&logins_mutex);
	}

	free(login);

	return ret;
}
