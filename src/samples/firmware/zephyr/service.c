/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>

#include <ocre/ocre.h>
#include <ocre/shell/zephyr.h>

static struct ocre_context *context;

static int ocre_service_init(void)
{
	/* The command "net ssh_key" saves the keys there, but does not open it */

	if (IS_ENABLED(CONFIG_SETTINGS) && settings_subsys_init()) {
		fprintf(stderr, "Failed to open the settings: the keys of SSH cannot be saved\n");
	}

	/* Initialize Ocre Library */

	if (ocre_initialize(NULL)) {
		return -1;
	}

	fprintf(stderr, "Initialized Ocre\n");

	if (IS_ENABLED(CONFIG_OCRE_TLS_TEST_RANDOM)) {
		fprintf(stderr,
			"Others can predict the random numbers of this simulator, so https is not secure here\n");
	}

	/* Create a context, in the directory of CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY */

	struct ocre_error error;

	context = ocre_create_context(NULL, &error);
	if (!context) {
		fprintf(stderr, "Failed to create Ocre context: %s\n", error.text);
		ocre_error_clear(&error);
		ocre_deinitialize();
		return -1;
	}

	fprintf(stderr, "Created Ocre context: %p\n", context);

	/* The shell starts now, and its commands have to find the server */

	if (ocre_shell_zephyr_listen()) {
		fprintf(stderr, "Failed to start the server for the commands: %s\n", strerror(errno));
		ocre_destroy_context(context);
		ocre_deinitialize();
		context = NULL;
		return -1;
	}

	return 0;
}

SYS_INIT(ocre_service_init, APPLICATION, 0);

int main(void)
{
	if (context) {
		ocre_shell_zephyr_serve(context);
	}

	return 0;
}
