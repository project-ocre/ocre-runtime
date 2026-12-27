/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <unistd.h>

#include <ocre/ocre.h>

static void print_exit_status(const char *name, int status)
{
	if (OCRE_WIFSIGNALED(status)) {
		fprintf(stderr, "%s terminated by signal %d\n", name, OCRE_WTERMSIG(status));
	} else {
		fprintf(stderr, "%s exited with code %d\n", name, OCRE_WEXITSTATUS(status));
	}
}

static int fail(const char *what, struct ocre_error *error)
{
	fprintf(stderr, "Failed to %s: %s\n", what, error->text);
	ocre_error_clear(error);

	return -1;
}

/* Create a container, run it until it ends, and remove it. If seconds is not zero, kill it after this time. */
static int run(struct ocre_context *ocre, const char *image, const struct ocre_container_args *args,
	       unsigned int seconds)
{
	int status;
	struct ocre_error error;

	/* A container that is not detached would block us until it ends */

	struct ocre_container *container = ocre_context_create_container(ocre, image, NULL, true, args, &error);
	if (!container) {
		return fail("create container", &error);
	}

	if (ocre_container_start(container, &error)) {
		return fail("start container", &error);
	}

	if (seconds) {
		sleep(seconds);

		if (ocre_container_kill(container, &error)) {
			return fail("kill container", &error);
		}
	}

	if (ocre_container_wait(container, &status, -1, &error)) {
		return fail("wait for container", &error);
	}

	print_exit_status(image, status);

	if (ocre_context_remove_container(ocre, container, &error)) {
		return fail("remove container", &error);
	}

	return 0;
}

int main(int argc, char *argv[])
{
	const struct ocre_container_args filesystem = {.capabilities = (const char *[]){"filesystem", NULL}};

	/* The same volume for both of them */

	const struct ocre_container_args shared = {.mounts = (const char *[]){"demo:/shared", NULL}};

	if (ocre_initialize(NULL)) {
		fprintf(stderr, "Failed to initialize the runtime engines\n");
		return 1;
	}

	struct ocre_error error;
	struct ocre_context *ocre = ocre_create_context(NULL, &error);
	if (!ocre) {
		fail("create ocre context", &error);
		return 1;
	}

	/* The last one would sleep for longer */

	if (run(ocre, "hello-world.wasm", NULL, 0) || run(ocre, "filesystem.wasm", &filesystem, 0) ||
	    run(ocre, "shared-filesystem-writer.wasm", &shared, 0) ||
	    run(ocre, "shared-filesystem-reader.wasm", &shared, 0) || run(ocre, "sleep5_return0.wasm", NULL, 2)) {
		return 1;
	}

	if (ocre_context_remove_volume(ocre, "demo", &error)) {
		fail("remove volume", &error);
		return 1;
	}

	ocre_destroy_context(ocre);

	ocre_deinitialize();

	fprintf(stdout, "Demo completed successfully\n");

	return 0;
}
