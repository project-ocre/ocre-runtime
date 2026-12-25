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

int k_work_submit(struct k_work *work)
{
	fake_gpio.submitted = work;

	return 1;
}

bool k_work_cancel_sync(struct k_work *work, struct k_work_sync *sync)
{
	const bool pending = fake_gpio.submitted == work;

	fake_gpio.submitted = NULL;

	return pending;
}

void fake_gpio_run_work(void)
{
	struct k_work *work = fake_gpio.submitted;

	fake_gpio.submitted = NULL;

	if (work) {
		work->handler(work);
	}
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
	if (!fake_gpio.callback_error) {
		fake_gpio.callback = callback;
	}

	return fake_gpio.callback_error;
}

int gpio_remove_callback(const struct device *port, struct gpio_callback *callback)
{
	fake_gpio.callback = NULL;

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

	if (changed && fake_gpio.callback && (fake_gpio.interrupt & edge)) {
		fake_gpio.callback->handler(&devices[0], fake_gpio.callback, fake_gpio.callback->pins);
	}
}
