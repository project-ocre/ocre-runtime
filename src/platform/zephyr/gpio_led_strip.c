/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Some boards only have a LED with a color, such as a WS2812, which gets its color as data. For Zephyr, this is a strip
 * of LEDs, and not a pin. This is a GPIO port on top of it, where each pin is one LED: 1 is white, and 0 is off. So it
 * can be led0, as on the other boards.
 *
 * There are only outputs. Sending the color takes some time, so it is not possible in an interrupt.
 */

#define DT_DRV_COMPAT ocre_led_strip_gpio

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/gpio/gpio_utils.h>
#include <zephyr/drivers/led_strip.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(gpio_led_strip, CONFIG_OCRE_LOG_LEVEL);

struct led_strip_gpio_config {
	struct gpio_driver_config common; /* Has to be the first one */
	const struct device *strip;
	struct led_rgb *pixels;
	uint8_t count;
	uint8_t brightness;
};

struct led_strip_gpio_data {
	struct gpio_driver_data common; /* Has to be the first one */
	struct k_mutex lock;
	gpio_port_value_t state;
};

/* The pins of clear, set and toggle are changed in this order. If it fails, the state is the one from before. */
static int update(const struct device *dev, gpio_port_pins_t clear, gpio_port_pins_t set, gpio_port_pins_t toggle)
{
	const struct led_strip_gpio_config *config = dev->config;
	struct led_strip_gpio_data *data = dev->data;

	if (k_is_in_isr()) {
		return -EWOULDBLOCK;
	}

	k_mutex_lock(&data->lock, K_FOREVER);

	gpio_port_value_t state = ((data->state & ~clear) | set) ^ toggle;

	/* The driver of the strip is allowed to change them, so write all of them each time */

	for (int i = 0; i < config->count; i++) {
		uint8_t level = state & BIT(i) ? config->brightness : 0;

		config->pixels[i] = (struct led_rgb){.r = level, .g = level, .b = level};
	}

	int rc = led_strip_update_rgb(config->strip, config->pixels, config->count);
	if (!rc) {
		data->state = state;
	}

	k_mutex_unlock(&data->lock);

	return rc;
}

static int led_strip_gpio_configure(const struct device *dev, gpio_pin_t pin, gpio_flags_t flags)
{
	if (!(flags & GPIO_OUTPUT) || (flags & (GPIO_INPUT | GPIO_SINGLE_ENDED | GPIO_PULL_UP | GPIO_PULL_DOWN))) {
		return -ENOTSUP;
	}

	return update(dev, flags & GPIO_OUTPUT_INIT_LOW ? BIT(pin) : 0, flags & GPIO_OUTPUT_INIT_HIGH ? BIT(pin) : 0,
		      0);
}

static int led_strip_gpio_get(const struct device *dev, gpio_port_value_t *value)
{
	const struct led_strip_gpio_data *data = dev->data;

	*value = data->state;

	return 0;
}

static int led_strip_gpio_set_masked(const struct device *dev, gpio_port_pins_t mask, gpio_port_value_t value)
{
	return update(dev, mask, mask & value, 0);
}

static int led_strip_gpio_set(const struct device *dev, gpio_port_pins_t pins)
{
	return update(dev, 0, pins, 0);
}

static int led_strip_gpio_clear(const struct device *dev, gpio_port_pins_t pins)
{
	return update(dev, pins, 0, 0);
}

static int led_strip_gpio_toggle(const struct device *dev, gpio_port_pins_t pins)
{
	return update(dev, 0, 0, pins);
}

static DEVICE_API(gpio, led_strip_gpio_api) = {
	.pin_configure = led_strip_gpio_configure,
	.port_get_raw = led_strip_gpio_get,
	.port_set_masked_raw = led_strip_gpio_set_masked,
	.port_set_bits_raw = led_strip_gpio_set,
	.port_clear_bits_raw = led_strip_gpio_clear,
	.port_toggle_bits = led_strip_gpio_toggle,
};

static int led_strip_gpio_init(const struct device *dev)
{
	const struct led_strip_gpio_config *config = dev->config;
	struct led_strip_gpio_data *data = dev->data;

	k_mutex_init(&data->lock);

	if (!device_is_ready(config->strip)) {
		LOG_ERR("The LED strip '%s' is not ready", config->strip->name);
		return -ENODEV;
	}

	/* They can have any color after a reset */

	return update(dev, 0, 0, 0);
}

#define LED_STRIP_GPIO_DEFINE(inst)                                                                                    \
	BUILD_ASSERT(DT_INST_PROP(inst, ngpios) >= 1 &&                                                                \
			     DT_INST_PROP(inst, ngpios) <= DT_PROP(DT_INST_PHANDLE(inst, led_strip), chain_length),    \
		     "ngpios has to be the number of LEDs of the strip, or less");                                     \
	BUILD_ASSERT(DT_INST_PROP(inst, ngpios) <= GPIO_MAX_PINS_PER_PORT, "A GPIO port can have at most 32 pins");    \
	BUILD_ASSERT(IN_RANGE(DT_INST_PROP(inst, brightness), 1, 255), "brightness has to be 1 to 255");               \
                                                                                                                       \
	static struct led_rgb led_strip_gpio_pixels_##inst[DT_INST_PROP(inst, ngpios)];                                \
	static struct led_strip_gpio_data led_strip_gpio_data_##inst;                                                  \
	static const struct led_strip_gpio_config led_strip_gpio_config_##inst = {                                     \
		.common = GPIO_COMMON_CONFIG_FROM_DT_INST(inst),                                                       \
		.strip = DEVICE_DT_GET(DT_INST_PHANDLE(inst, led_strip)),                                              \
		.pixels = led_strip_gpio_pixels_##inst,                                                                \
		.count = DT_INST_PROP(inst, ngpios),                                                                   \
		.brightness = DT_INST_PROP(inst, brightness),                                                          \
	};                                                                                                             \
	DEVICE_DT_INST_DEFINE(inst, led_strip_gpio_init, NULL, &led_strip_gpio_data_##inst,                            \
			      &led_strip_gpio_config_##inst, POST_KERNEL, CONFIG_OCRE_GPIO_LED_STRIP_INIT_PRIORITY,    \
			      &led_strip_gpio_api);

DT_INST_FOREACH_STATUS_OKAY(LED_STRIP_GPIO_DEFINE)
