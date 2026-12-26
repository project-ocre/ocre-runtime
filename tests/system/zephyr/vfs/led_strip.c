/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT ocre_test_led_strip

#include <errno.h>
#include <string.h>

#include <zephyr/device.h>

#include "led_strip.h"

#define LENGTH 3

static struct led_rgb colors[LENGTH] = {{.r = 1}, {.g = 2}, {.b = 3}};
static bool failing;

static int strip_update_rgb(const struct device *dev, struct led_rgb *pixels, size_t count)
{
	if (failing) {
		return -EIO;
	}

	memcpy(colors, pixels, count * sizeof(*pixels));

	/* The drivers are allowed to do this */

	memset(pixels, 0xa5, count * sizeof(*pixels));

	return 0;
}

static size_t strip_length(const struct device *dev)
{
	return LENGTH;
}

struct led_rgb test_led_strip_get(int index)
{
	return colors[index];
}

void test_led_strip_fail(bool fail)
{
	failing = fail;
}

static DEVICE_API(led_strip, strip_api) = {
	.update_rgb = strip_update_rgb,
	.length = strip_length,
};

static int strip_init(const struct device *dev)
{
	const bool *broken = dev->config;

	return *broken ? -EIO : 0;
}

#define STRIP_DEFINE(inst)                                                                                             \
	static const bool broken_##inst = DT_INST_PROP(inst, broken);                                                  \
	DEVICE_DT_INST_DEFINE(inst, strip_init, NULL, NULL, &broken_##inst, POST_KERNEL,                               \
			      CONFIG_LED_STRIP_INIT_PRIORITY, &strip_api);

DT_INST_FOREACH_STATUS_OKAY(STRIP_DEFINE)
