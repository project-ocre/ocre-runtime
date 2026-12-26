/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <fcntl.h>
#include <unistd.h>

#include <ocre/platform/empty_input.h>

int ocre_platform_open_empty_input(void)
{
	return open("/dev/null", O_RDONLY | O_CLOEXEC);
}

void ocre_platform_close_empty_input(int fd)
{
	close(fd);
}
