/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_CLOCK_H
#define OCRE_PLATFORM_CLOCK_H

#include <stdint.h>

/**
 * @brief How far the clocks of the system can be behind the ones of a container
 *
 * On Zephyr, they only move in steps, for example every 10 ms, but the runtime engine has a better clock for the
 * containers. Add this to the start of a time that must not be too short for a container.
 *
 * @return In nanoseconds. 0 if both are the same clock.
 */
int64_t ocre_platform_clock_delay(void);

#endif /* OCRE_PLATFORM_CLOCK_H */
