/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>

#include <ocre/platform/config.h>
#include <ocre/platform/gpio.h>
#include <ocre/platform/log.h>

LOG_MODULE_REGISTER(platform_gpio, CONFIG_OCRE_LOG_LEVEL);

struct ocre_platform_gpio {
	const struct device *port;
	gpio_pin_t pin;
	gpio_flags_t flags;
	bool edge;

	/* Only with edge. An interrupt cannot call changed(), so it uses the system work queue. */

	struct gpio_callback callback;
	struct k_work work;
	atomic_t changes;
	void (*changed)(void *arg);
	void *arg;
	gpio_flags_t interrupt;
	struct ocre_platform_gpio *next;
};

/* The pins with edge. Several of them can be the same pin of the board. Each one has its callback, but the
 * configuration and the interrupt are the same for all, because a change would take the interrupts away from the ones
 * that wait.
 */

static struct ocre_platform_gpio *edge_pins;
static K_MUTEX_DEFINE(edge_pins_lock);

static void pin_changed(const struct device *port, struct gpio_callback *callback, gpio_port_pins_t pins)
{
	struct ocre_platform_gpio *gpio = CONTAINER_OF(callback, struct ocre_platform_gpio, callback);

	atomic_inc(&gpio->changes);
	k_work_submit(&gpio->work);
}

static void call_changed(struct k_work *work)
{
	struct ocre_platform_gpio *gpio = CONTAINER_OF(work, struct ocre_platform_gpio, work);

	gpio->changed(gpio->arg);
}

/* Only the name says what it is, and the functions for GPIO would crash with another type of device */
static bool is_port(const struct device *port)
{
	return port && DEVICE_API_IS(gpio, port) && device_is_ready(port);
}

/* The pins that the board gives a name to. These are the usual aliases of the devicetree. */

struct named_pin {
	const char *name;
	const char *port; /* Not a pointer to the device, because its driver does not have to be in the build */
	gpio_pin_t pin;
	gpio_dt_flags_t flags;
};

/* An alias can also be for something else, such as a PWM */

#define NAMED_PIN_OF(alias, node)                                                                                      \
	IF_ENABLED(DT_NODE_HAS_PROP(node, gpios), ({.name = STRINGIFY(alias),                                          \
						    .port = DEVICE_DT_NAME(DT_GPIO_CTLR(node, gpios)),                 \
						    .pin = DT_GPIO_PIN(node, gpios),                                   \
						    .flags = DT_GPIO_FLAGS(node, gpios)}, ))
#define NAMED_PIN(index, prefix) NAMED_PIN_OF(prefix##index, DT_ALIAS(prefix##index))

static const struct named_pin named_pins[] = {
	LISTIFY(16, NAMED_PIN, (), led) LISTIFY(16, NAMED_PIN, (), sw){0},
};

static const struct named_pin *find_named_pin(const char *name)
{
	for (const struct named_pin *item = named_pins; item->name; item++) {
		if (!strcmp(item->name, name)) {
			return item;
		}
	}

	return NULL;
}

static int find_pin_by_name(const char *name, struct ocre_platform_gpio *gpio, gpio_flags_t *flags)
{
	const struct named_pin *named = find_named_pin(name);

	if (!named) {
		LOG_ERR("This board does not have a pin with the name '%s'", name);
		return -ENODEV;
	}

	gpio->port = device_get_binding(named->port);
	if (!is_port(gpio->port)) {
		LOG_ERR("The GPIO port of '%s' is not ready, or its driver is not enabled", name);
		return -ENODEV;
	}

	gpio->pin = named->pin;
	*flags = named->flags;

	return 0;
}

static int find_pin(const struct ocre_platform_gpio_options *options, struct ocre_platform_gpio *gpio,
		    gpio_flags_t *flags)
{
	static const gpio_flags_t pulls[] = {
		[OCRE_PLATFORM_GPIO_PULL_NONE] = 0,
		[OCRE_PLATFORM_GPIO_PULL_UP] = GPIO_PULL_UP,
		[OCRE_PLATFORM_GPIO_PULL_DOWN] = GPIO_PULL_DOWN,
	};

	gpio->port = device_get_by_dt_nodelabel(options->port);
	if (!is_port(gpio->port)) {
		LOG_ERR("There is no GPIO port '%s'", options->port);
		return -ENODEV;
	}

	const struct gpio_driver_config *config = gpio->port->config;
	if (options->number >= GPIO_MAX_PINS_PER_PORT || !(config->port_pin_mask & BIT(options->number))) {
		LOG_ERR("The port '%s' does not have pin %u", options->port, (unsigned int)options->number);
		return -EINVAL;
	}

	gpio->pin = (gpio_pin_t)options->number;
	*flags = pulls[options->pull] | (options->active_low ? GPIO_ACTIVE_LOW : GPIO_ACTIVE_HIGH);

	return 0;
}

/* Somebody who already waits for this pin of the board, or NULL */
static const struct ocre_platform_gpio *find_edge_pin(const struct ocre_platform_gpio *gpio)
{
	const struct ocre_platform_gpio *other = edge_pins;

	while (other && (other->port != gpio->port || other->pin != gpio->pin)) {
		other = other->next;
	}

	return other;
}

/* With edge_pins_lock */
static int configure_pin(struct ocre_platform_gpio *gpio, const struct ocre_platform_gpio_options *options)
{
	static const gpio_flags_t edges[] = {
		[OCRE_PLATFORM_GPIO_EDGE_NONE] = 0,
		[OCRE_PLATFORM_GPIO_EDGE_RISING] = GPIO_INT_EDGE_TO_ACTIVE,
		[OCRE_PLATFORM_GPIO_EDGE_FALLING] = GPIO_INT_EDGE_TO_INACTIVE,
		[OCRE_PLATFORM_GPIO_EDGE_BOTH] = GPIO_INT_EDGE_BOTH,
	};
	const struct ocre_platform_gpio *other = find_edge_pin(gpio);
	int rc;

	gpio->edge = options->edge != OCRE_PLATFORM_GPIO_EDGE_NONE;
	gpio->interrupt = edges[options->edge];

	if (other && (other->flags != gpio->flags || (gpio->edge && other->interrupt != gpio->interrupt))) {
		return -EBUSY;
	}

	/* Doing this again could also disable the interrupt */

	if (!other) {
		rc = gpio_pin_configure(gpio->port, gpio->pin, gpio->flags);
		if (rc) {
			return rc;
		}
	}

	if (!gpio->edge) {
		return 0;
	}

	gpio->changed = options->changed;
	gpio->arg = options->arg;
	k_work_init(&gpio->work, call_changed);
	gpio_init_callback(&gpio->callback, pin_changed, BIT(gpio->pin));

	rc = gpio_add_callback(gpio->port, &gpio->callback);
	if (rc) {
		return rc;
	}

	if (!other) {
		rc = gpio_pin_interrupt_configure(gpio->port, gpio->pin, gpio->interrupt);
		if (rc) {
			gpio_remove_callback(gpio->port, &gpio->callback);
			return rc;
		}
	}

	gpio->next = edge_pins;
	edge_pins = gpio;

	return 0;
}

static void stop_interrupt(struct ocre_platform_gpio *gpio)
{
	k_mutex_lock(&edge_pins_lock, K_FOREVER);

	struct ocre_platform_gpio **position = &edge_pins;
	while (*position != gpio) {
		position = &(*position)->next;
	}
	*position = gpio->next;

	if (!find_edge_pin(gpio)) {
		gpio_pin_interrupt_configure(gpio->port, gpio->pin, GPIO_INT_DISABLE);
	}

	k_mutex_unlock(&edge_pins_lock);
}

int ocre_platform_gpio_open(const struct ocre_platform_gpio_options *options, struct ocre_platform_gpio **pin)
{
	gpio_flags_t flags;

	struct ocre_platform_gpio *gpio = calloc(1, sizeof(*gpio));
	if (!gpio) {
		return -ENOMEM;
	}

	int rc = options->name ? find_pin_by_name(options->name, gpio, &flags) : find_pin(options, gpio, &flags);
	if (rc) {
		free(gpio);
		return rc;
	}

	gpio->flags = flags | (options->output ? GPIO_OUTPUT_INACTIVE : GPIO_INPUT);

	k_mutex_lock(&edge_pins_lock, K_FOREVER);
	rc = configure_pin(gpio, options);
	k_mutex_unlock(&edge_pins_lock);

	if (rc) {
		LOG_ERR("Failed to configure pin %d of '%s'%s: rc=%d", (int)gpio->pin, gpio->port->name,
			rc == -EBUSY ? ", because somebody waits for its changes in another way" : "", rc);
		free(gpio);
		return rc;
	}

	*pin = gpio;

	return 0;
}

void ocre_platform_gpio_close(struct ocre_platform_gpio *pin)
{
	if (pin->edge) {
		struct k_work_sync sync;

		stop_interrupt(pin);
		gpio_remove_callback(pin->port, &pin->callback);
		k_work_cancel_sync(&pin->work, &sync);
	}

	free(pin);
}

int ocre_platform_gpio_get(struct ocre_platform_gpio *pin)
{
	return gpio_pin_get(pin->port, pin->pin);
}

int ocre_platform_gpio_set(struct ocre_platform_gpio *pin, bool active)
{
	return gpio_pin_set(pin->port, pin->pin, active);
}

unsigned int ocre_platform_gpio_changes(struct ocre_platform_gpio *pin, int *fd)
{
	*fd = -1;

	return (unsigned int)atomic_get(&pin->changes);
}
