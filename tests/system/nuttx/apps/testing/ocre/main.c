/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ocre/platform/config.h>

#include <preload.h>

#include "tests.h"

#ifdef CONFIG_COVERAGE_ALL
#include <stdlib.h>
#include <sys/boardctl.h>
#endif

#ifdef OCRE_TEST_CLIENT
#include <sched.h>
#include <unistd.h>

#include <ocre/ipc/transport.h>
#include <ocre/platform/local.h>

int ocred_main(int argc, char *argv[]);

/* If this fails, the time limit ends the test. The messages tell why. */
static void start_daemon(void)
{
	int s;

	task_create("ocred", CONFIG_SYSTEM_OCRE_DAEMON_PRIORITY, CONFIG_SYSTEM_OCRE_DAEMON_STACKSIZE, ocred_main, NULL);

	while ((s = ocre_platform_local_connect(CONFIG_OCRE_SOCKET_PATH)) < 0) {
		usleep(20000);
	}

	close(s);
}
#endif

/* The first program that NuttX starts. Everything is in a tmpfs, that the board mounts at /tmp. */
int main(void)
{
	if (ocre_firmware_create_directories(CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY)) {
		return 1;
	}

#ifdef OCRE_TEST_CLIENT
	start_daemon();
#endif

	if (ocre_firmware_preload()) {
		return 1;
	}

	int rc = ocre_test_suite();

#ifdef CONFIG_COVERAGE_ALL
	/* The simulator only writes the data when it ends */

	boardctl(BOARDIOC_POWEROFF, EXIT_SUCCESS);
#endif

	return rc;
}
