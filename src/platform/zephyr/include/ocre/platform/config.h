/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_ZEPHYR_H
#define OCRE_PLATFORM_ZEPHYR_H

/**
 * @file
 * @brief The options are not here: Zephyr includes autoconf.h automatically
 */

/**
 * @brief CLOCK_REALTIME of a container does not show the date
 *
 * The runtime engine gives the time since the start for all the clocks. So this clock does not move when the firmware
 * sets the date, and a timer for it must not do this either.
 */
#define OCRE_PLATFORM_CONTAINER_WITHOUT_DATE 1

#endif /* OCRE_PLATFORM_ZEPHYR_H */
