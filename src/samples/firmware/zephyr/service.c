/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <ocre/ocre.h>

#include <zephyr/init.h>
#include <zephyr/kernel.h>

/* Keep a reference to the single instance of the runtime */

struct ocre_context *ocre_global_context = NULL;

static int ocre_service_init(void)
{
	/* Initialize Ocre Library */

	if (ocre_initialize(NULL)) {
		return -1;
	}

	fprintf(stderr, "Initialized Ocre\n");

	/* Create a context, in the directory of CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY */

	struct ocre_error error;

	ocre_global_context = ocre_create_context(NULL, &error);
	if (!ocre_global_context) {
		fprintf(stderr, "Failed to create Ocre context: %s\n", error.text);
		ocre_error_clear(&error);
		ocre_deinitialize();
		return -1;
	}

	fprintf(stderr, "Created Ocre context: %p\n", ocre_global_context);

	return 0;
}

SYS_INIT(ocre_service_init, APPLICATION, 0);

#ifdef CONFIG_OCRE_KEEP_CONTAINERS
int main(void)
{
	if (!ocre_global_context) {
		return 0;
	}

	/* The shell already works. If a container resets the device each time, the user can remove it now. */

	k_sleep(K_SECONDS(CONFIG_OCRE_START_DELAY));

	if (ocre_context_start_at_boot(ocre_global_context)) {
		fprintf(stderr, "Failed to start some of the containers\n");
	}

	return 0;
}
#endif
