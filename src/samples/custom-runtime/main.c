/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <fcntl.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <unistd.h>

#include <ocre/ocre.h>

#include "script_runtime.h"

/* Print the reason of a failure. This returns false, so that the caller can too. */
static bool fail(struct ocre_error *error)
{
	fprintf(stderr, "%s\n", error->text);
	ocre_error_clear(error);

	return false;
}

/* The files in the directory "images" are made with the Containerfile there */
static bool load_image(struct ocre_context *context, const char *name)
{
	char path[PATH_MAX];
	struct ocre_error error;

	snprintf(path, sizeof(path), "%s/%s.tar", IMAGES_DIRECTORY, name);

	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		perror(path);
		return false;
	}

	const int rc = ocre_context_load_image(context, fd, name, NULL, &error);

	close(fd);

	return rc ? fail(&error) : true;
}

static struct ocre_container *start(struct ocre_context *context, const char *image)
{
	/* The label of the image has the name of the runtime engine. For an image without it, add it to the arguments.
	 */

	struct ocre_error error;
	struct ocre_container *container = ocre_context_create_container(context, image, NULL, true, NULL, &error);

	if (!container || ocre_container_start(container, &error)) {
		fail(&error);
		return NULL;
	}

	return container;
}

static bool print_exit_status(struct ocre_container *container)
{
	int status;
	struct ocre_error error;

	if (ocre_container_wait(container, &status, -1, &error)) {
		return fail(&error);
	}

	if (OCRE_WIFEXITED(status)) {
		printf("%s: exit code %d\n", ocre_container_get_image(container), OCRE_WEXITSTATUS(status));
	} else {
		printf("%s: terminated by signal %d\n", ocre_container_get_image(container), OCRE_WTERMSIG(status));
	}

	return true;
}

static bool run(struct ocre_context *context)
{
	if (!load_image(context, "hello") || !load_image(context, "forever")) {
		return false;
	}

	/* This one ends by itself */

	struct ocre_container *container = start(context, "hello");
	if (!container || !print_exit_status(container)) {
		return false;
	}

	/* And this one does not */

	container = start(context, "forever");
	if (!container) {
		return false;
	}

	sleep(1);

	struct ocre_error error;

	return ocre_container_kill(container, &error) ? fail(&error) : print_exit_status(container);
}

int main(void)
{
	/* The containers write directly to the file descriptor, so do not keep our own output in a buffer */

	setvbuf(stdout, NULL, _IONBF, 0);

	const struct ocre_runtime_vtable *const runtimes[] = {&ocre_sample_script_vtable, NULL};

	if (ocre_initialize(runtimes)) {
		fprintf(stderr, "Failed to initialize Ocre\n");
		return 1;
	}

	struct ocre_error error;
	struct ocre_context *context = ocre_create_context(NULL, &error);

	bool ok = context ? run(context) : fail(&error);
	if (!ok) {
		fprintf(stderr, "Failed to run the containers\n");
	}

	/* This also removes the containers and destroys the context */

	ocre_deinitialize();

	return ok ? 0 : 1;
}
