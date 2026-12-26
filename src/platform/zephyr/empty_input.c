/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ocre/platform/empty_input.h>

/* The standard input is always at its end: Zephyr never reads the console for it. So this does not need one more of the
 * few file descriptors.
 */
int ocre_platform_open_empty_input(void)
{
	/* Zephyr does not define STDIN_FILENO */

	return 0;
}

void ocre_platform_close_empty_input(int fd)
{
	(void)fd;
}
