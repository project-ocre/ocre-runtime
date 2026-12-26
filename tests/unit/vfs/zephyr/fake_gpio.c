/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <sched.h>
#include <string.h>

#include "fake_gpio.h"

struct fake_gpio fake_gpio;

static const struct gpio_driver_config config = {.port_pin_mask = 0xf};

static const struct device devices[] = {
	{.name = "port0", .config = &config, .api = FAKE_API_gpio, .ready = true},
	{.name = "broken", .config = &config, .api = FAKE_API_gpio, .ready = false},
	{.name = "uart0", .api = FAKE_API_uart, .ready = true},
};

const struct device *device_get_by_dt_nodelabel(const char *label)
{
	for (size_t i = 0; i < sizeof(devices) / sizeof(devices[0]); i++) {
		if (!strcmp(devices[i].name, label)) {
			return &devices[i];
		}
	}

	return NULL;
}

const struct device *device_get_binding(const char *name)
{
	const struct device *device = device_get_by_dt_nodelabel(name);

	/* As in Zephyr */

	return device && device->ready ? device : NULL;
}

bool device_is_ready(const struct device *device)
{
	return device->ready;
}

void k_work_init(struct k_work *work, void (*handler)(struct k_work *work))
{
	work->handler = handler;
}

/* Puts a pointer where there is none, or takes it away. Returns false if there is nothing to do. */

static bool replace(void **list, void *old, void *new)
{
	for (int i = 0; i < FAKE_GPIO_USERS; i++) {
		if (list[i] == old) {
			list[i] = new;
			return true;
		}
	}

	return false;
}

static int count(void **list)
{
	int used = 0;

	for (int i = 0; i < FAKE_GPIO_USERS; i++) {
		used += list[i] != NULL;
	}

	return used;
}

int k_work_submit(struct k_work *work)
{
	/* A work is only once in the queue */

	if (replace((void **)fake_gpio.submitted, work, work)) {
		return 0;
	}

	return replace((void **)fake_gpio.submitted, NULL, work) ? 1 : -1;
}

bool k_work_cancel_sync(struct k_work *work, struct k_work_sync *sync)
{
	return replace((void **)fake_gpio.submitted, work, NULL);
}

void fake_gpio_run_work(void)
{
	for (int i = 0; i < FAKE_GPIO_USERS; i++) {
		struct k_work *work = fake_gpio.submitted[i];

		fake_gpio.submitted[i] = NULL;

		if (work) {
			work->handler(work);
		}
	}
}

int fake_gpio_callbacks(void)
{
	return count((void **)fake_gpio.callbacks);
}

int fake_gpio_pending(void)
{
	return count((void **)fake_gpio.submitted);
}

void sys_slist_init(sys_slist_t *list)
{
	list->first = NULL;
}

void sys_slist_append(sys_slist_t *list, sys_snode_t *node)
{
	sys_snode_t **position = &list->first;

	while (*position) {
		position = &(*position)->next;
	}

	node->next = NULL;
	*position = node;
}

bool sys_slist_find_and_remove(sys_slist_t *list, sys_snode_t *node)
{
	for (sys_snode_t **position = &list->first; *position; position = &(*position)->next) {
		if (*position == node) {
			*position = node->next;
			return true;
		}
	}

	return false;
}

void gpio_init_callback(struct gpio_callback *callback,
			void (*handler)(const struct device *port, struct gpio_callback *callback,
					gpio_port_pins_t pins),
			gpio_port_pins_t pins)
{
	callback->handler = handler;
	callback->pins = pins;
}

int gpio_add_callback(const struct device *port, struct gpio_callback *callback)
{
	if (fake_gpio.callback_error) {
		return fake_gpio.callback_error;
	}

	return replace((void **)fake_gpio.callbacks, NULL, callback) ? 0 : -1;
}

int gpio_remove_callback(const struct device *port, struct gpio_callback *callback)
{
	replace((void **)fake_gpio.callbacks, callback, NULL);

	return 0;
}

int gpio_pin_interrupt_configure(const struct device *port, gpio_pin_t pin, gpio_flags_t flags)
{
	if (!fake_gpio.interrupt_error) {
		fake_gpio.interrupt = flags;
	}

	return fake_gpio.interrupt_error;
}

int gpio_pin_configure(const struct device *port, gpio_pin_t pin, gpio_flags_t flags)
{
	fake_gpio.pin = pin;
	fake_gpio.flags = flags;

	if (flags & GPIO_OUTPUT_INACTIVE) {
		fake_gpio.level = 0;
	}

	return fake_gpio.configure_error;
}

int gpio_pin_get(const struct device *port, gpio_pin_t pin)
{
	return fake_gpio.get_error ? fake_gpio.get_error : fake_gpio.level;
}

int gpio_pin_set(const struct device *port, gpio_pin_t pin, int value)
{
	if (!fake_gpio.set_error) {
		fake_gpio.unchanged += fake_gpio.level == value;
		fake_gpio.level = value;

		/* So that another thread can come in between */

		sched_yield();
	}

	return fake_gpio.set_error;
}

void fake_gpio_change(int level)
{
	const gpio_flags_t edge = level ? GPIO_INT_EDGE_TO_ACTIVE : GPIO_INT_EDGE_TO_INACTIVE;
	const bool changed = fake_gpio.level != level;

	fake_gpio.level = level;

	/* The interrupt is the one of the pin, for all its callbacks */

	for (int i = 0; changed && (fake_gpio.interrupt & edge) && i < FAKE_GPIO_USERS; i++) {
		struct gpio_callback *callback = fake_gpio.callbacks[i];

		if (callback) {
			callback->handler(&devices[0], callback, callback->pins);
		}
	}
}
