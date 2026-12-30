/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <fcntl.h>
#include <unistd.h>

#include <ocre/platform/local.h>

int ocre_platform_local_pipe(int ends[2])
{
	return pipe2(ends, O_CLOEXEC);
}
