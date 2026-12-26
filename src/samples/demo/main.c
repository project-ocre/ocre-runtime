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

/* Create a container, run it until it ends, and remove it. If seconds is not zero, kill it after this time. */
static int run(struct ocre_context *ocre, const char *image, const struct ocre_container_args *args,
	       unsigned int seconds)
{
	int status;

	/* A container that is not detached would block us until it ends */

	struct ocre_container *container = ocre_context_create_container(
		ocre, image, "wamr/wasip1", NULL, true, false, args, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
	if (!container) {
		fprintf(stderr, "Failed to create container\n");
		return -1;
	}

	if (ocre_container_start(container)) {
		fprintf(stderr, "Failed to start container\n");
		return -1;
	}

	if (seconds) {
		sleep(seconds);

		if (ocre_container_kill(container)) {
			fprintf(stderr, "Failed to kill container\n");
			return -1;
		}
	}

	if (ocre_container_wait(container, &status)) {
		fprintf(stderr, "Failed to wait for container\n");
		return -1;
	}

	print_exit_status(image, status);

	if (ocre_context_remove_container(ocre, container)) {
		fprintf(stderr, "Failed to remove container\n");
		return -1;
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

	struct ocre_context *ocre = ocre_create_context(NULL);
	if (!ocre) {
		fprintf(stderr, "Failed to create ocre context\n");
		return 1;
	}

	/* The last one would sleep for longer */

	if (run(ocre, "hello-world.wasm", NULL, 0) || run(ocre, "filesystem.wasm", &filesystem, 0) ||
	    run(ocre, "shared-filesystem-writer.wasm", &shared, 0) ||
	    run(ocre, "shared-filesystem-reader.wasm", &shared, 0) || run(ocre, "sleep5_return0.wasm", NULL, 2)) {
		return 1;
	}

	if (ocre_context_remove_volume(ocre, "demo")) {
		fprintf(stderr, "Failed to remove volume\n");
		return 1;
	}

	ocre_destroy_context(ocre);

	ocre_deinitialize();

	fprintf(stdout, "Demo completed successfully\n");

	return 0;
}
