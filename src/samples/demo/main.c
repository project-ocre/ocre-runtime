/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <unistd.h>

#include <ocre/ocre.h>

#ifdef CONFIG_ARCH_POSIX
#include "nsi_main.h"
#endif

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

static int run_all(struct ocre_context *ocre)
{
	struct ocre_error error;
	const struct ocre_container_args filesystem = {.capabilities = (const char *[]){"filesystem", NULL}};

	/* The same volume for both of them */

	const struct ocre_container_args shared = {.mounts = (const char *[]){"demo:/shared", NULL}};

	/* The last one would sleep for longer */

	if (run(ocre, "hello-world", NULL, 0) || run(ocre, "filesystem", &filesystem, 0) ||
	    run(ocre, "shared-filesystem-writer", &shared, 0) || run(ocre, "shared-filesystem-reader", &shared, 0) ||
	    run(ocre, "sleep5_return0", NULL, 2)) {
		return -1;
	}

	return ocre_context_remove_volume(ocre, "demo", &error) ? fail("remove volume", &error) : 0;
}

/* The simulator of Zephyr does not end by itself */
static int end(int status)
{
#ifdef CONFIG_ARCH_POSIX
	nsi_exit(status);
#endif

	return status;
}

int main(int argc, char *argv[])
{
	if (ocre_initialize(NULL)) {
		fprintf(stderr, "Failed to initialize the runtime engines\n");
		return end(1);
	}

	struct ocre_error error;
	struct ocre_context *ocre = ocre_create_context(NULL, &error);
	const int rc = ocre ? run_all(ocre) : fail("create ocre context", &error);

	/* Also after a failure. On NuttX, a program that ends does not free its memory. */

	if (ocre) {
		ocre_destroy_context(ocre);
	}

	ocre_deinitialize();

	if (!rc) {
		fprintf(stdout, "Demo completed successfully\n");
	}

	return end(rc ? 1 : 0);
}
