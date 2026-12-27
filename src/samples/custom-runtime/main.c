/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <unistd.h>

#include <ocre/ocre.h>

#include "script_runtime.h"

static bool create_image(struct ocre_context *context, const char *name, const char *script)
{
	char path[PATH_MAX];

	snprintf(path, sizeof(path), "%s/images/%s", ocre_context_get_working_directory(context), name);

	FILE *file = fopen(path, "w");
	if (!file) {
		perror(path);
		return false;
	}

	bool ok = fputs(script, file) >= 0;

	return !fclose(file) && ok;
}

/* Print the reason of a failure. This returns false, so that the caller can too. */
static bool fail(struct ocre_error *error)
{
	fprintf(stderr, "%s\n", error->text);
	ocre_error_clear(error);

	return false;
}

static struct ocre_container *start(struct ocre_context *context, const char *image)
{
	/* Without the name of the runtime engine, Ocre uses the one for WebAssembly */

	const struct ocre_container_args arguments = {.runtime = ocre_sample_script_vtable.runtime_name};

	struct ocre_error error;
	struct ocre_container *container =
		ocre_context_create_container(context, image, NULL, true, &arguments, &error);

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
	if (!create_image(context, "hello.script", "echo Hello from a script!\nsleep 1\nexit 3\n") ||
	    !create_image(context, "forever.script", "echo Sleeping...\nsleep 999999\necho This is never printed\n")) {
		return false;
	}

	/* This one ends by itself */

	struct ocre_container *container = start(context, "hello.script");
	if (!container || !print_exit_status(container)) {
		return false;
	}

	/* And this one does not */

	container = start(context, "forever.script");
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
