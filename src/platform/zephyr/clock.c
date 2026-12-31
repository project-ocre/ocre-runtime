/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <time.h>

#include <ocre/platform/clock.h>

int64_t ocre_platform_clock_delay(void)
{
	struct timespec step = {.tv_nsec = 1};

	clock_getres(CLOCK_MONOTONIC, &step);

	return (int64_t)step.tv_sec * 1000000000 + step.tv_nsec - 1;
}
