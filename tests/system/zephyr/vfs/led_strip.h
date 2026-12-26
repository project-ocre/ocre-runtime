/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>

#include <zephyr/drivers/led_strip.h>

/* What the first strip of the test got last */
struct led_rgb test_led_strip_get(int index);

/* Make the next updates fail, or work again */
void test_led_strip_fail(bool fail);
