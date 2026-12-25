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
#include <zephyr/sys/slist.h>

#include <ocre/platform/config.h>
#include <ocre/platform/log.h>

#include "../../../vfs/drivers.h"

LOG_MODULE_REGISTER(vfs_gpio, CONFIG_OCRE_LOG_LEVEL);

/*
 * A pin of a GPIO port. The content is the logical level, as "0\n" or "1\n".
 *
 * - An output is changed by writing "0", "1" or "toggle". A read returns the last one that was written.
 * - An input without the option edge is a file with the current level.
 * - With edge, it is a device where each read waits for the next change, and then returns the level. If there is more
 *   than one change between two reads, they are seen as one.
 */

struct gpio_mount {
	const struct device *port;
	gpio_pin_t pin;
	bool output;
	bool edge;
	bool level; /* Only for an output */

	/* Only with edge. An interrupt cannot call ocre_vfs_notify(), so it uses the system work queue. */

	struct gpio_callback callback;
	struct k_work work;
	atomic_t changes;
	struct k_mutex lock;
	sys_slist_t files;
};

struct gpio_file {
	sys_snode_t node;
	struct ocre_vfs_file *file;
	struct gpio_mount *mount;
	atomic_val_t seen; /* The value of changes in the last read */
};

static void pin_changed(const struct device *port, struct gpio_callback *callback, gpio_port_pins_t pins)
{
	struct gpio_mount *mount = CONTAINER_OF(callback, struct gpio_mount, callback);

	atomic_inc(&mount->changes);
	k_work_submit(&mount->work);
}

static void notify_files(struct k_work *work)
{
	struct gpio_mount *mount = CONTAINER_OF(work, struct gpio_mount, work);
	struct gpio_file *data;

	k_mutex_lock(&mount->lock, K_FOREVER);

	SYS_SLIST_FOR_EACH_CONTAINER(&mount->files, data, node)
	{
		ocre_vfs_notify(data->file);
	}

	k_mutex_unlock(&mount->lock);
}

/* Returns -EINVAL if the option has another value. If it was not given, the flags do not change. */
static int parse_choice(const struct ocre_vfs_options *options, const char *name, const char *const *values,
			const gpio_flags_t *value_flags, gpio_flags_t *flags)
{
	const char *value = ocre_vfs_option(options, name);

	if (!value) {
		return 0;
	}

	for (int i = 0; values[i]; i++) {
		if (!strcmp(values[i], value)) {
			*flags |= value_flags[i];
			return 0;
		}
	}

	LOG_ERR("Invalid value for the option '%s': '%s'", name, value);

	return -EINVAL;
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

static int start_interrupt(struct gpio_mount *mount, gpio_flags_t edge)
{
	k_mutex_init(&mount->lock);
	k_work_init(&mount->work, notify_files);
	sys_slist_init(&mount->files);
	gpio_init_callback(&mount->callback, pin_changed, BIT(mount->pin));

	int rc = gpio_add_callback(mount->port, &mount->callback);
	if (rc) {
		return rc;
	}

	rc = gpio_pin_interrupt_configure(mount->port, mount->pin, edge);
	if (rc) {
		gpio_remove_callback(mount->port, &mount->callback);
	}

	return rc;
}

/* With the option name, the devicetree says everything about the pin */
static int find_pin_by_name(const struct ocre_vfs_options *options, const char *name, const struct device **port,
			    gpio_pin_t *pin, gpio_flags_t *flags)
{
	static const char *const others[] = {"port", "pin", "low", "pull", NULL};

	for (int i = 0; others[i]; i++) {
		if (ocre_vfs_option(options, others[i])) {
			LOG_ERR("The option '%s' is not possible together with name", others[i]);
			return -EINVAL;
		}
	}

	const struct named_pin *named = find_named_pin(name);
	if (!named) {
		LOG_ERR("This board does not have a pin with the name '%s'", name);
		return -ENODEV;
	}

	*port = device_get_binding(named->port);
	if (!is_port(*port)) {
		LOG_ERR("The GPIO port of '%s' is not ready, or its driver is not enabled", name);
		return -ENODEV;
	}

	*pin = named->pin;
	*flags = named->flags;

	return 0;
}

static int find_pin(const struct ocre_vfs_options *options, const struct device **port, gpio_pin_t *pin,
		    gpio_flags_t *flags)
{
	static const char *const pulls[] = {"up", "down", NULL};
	static const gpio_flags_t pull_flags[] = {GPIO_PULL_UP, GPIO_PULL_DOWN};
	const char *port_name = ocre_vfs_option(options, "port");
	const char *active_low = ocre_vfs_option(options, "low");
	uint64_t number = 0;

	*flags = active_low ? GPIO_ACTIVE_LOW : GPIO_ACTIVE_HIGH;

	if (!port_name || !ocre_vfs_option(options, "pin") || (active_low && *active_low)) {
		LOG_ERR("The pin is given by name=NAME, or by port=LABEL, pin=NUMBER, low and pull=up|down");
		return -EINVAL;
	}

	if (ocre_vfs_option_number(options, "pin", 0, GPIO_MAX_PINS_PER_PORT - 1, &number) ||
	    parse_choice(options, "pull", pulls, pull_flags, flags)) {
		return -EINVAL;
	}

	*port = device_get_by_dt_nodelabel(port_name);
	if (!is_port(*port)) {
		LOG_ERR("There is no GPIO port '%s'", port_name);
		return -ENODEV;
	}

	const struct gpio_driver_config *config = (*port)->config;
	if (!(config->port_pin_mask & BIT(number))) {
		LOG_ERR("The port '%s' does not have pin %d", port_name, (int)number);
		return -EINVAL;
	}

	*pin = (gpio_pin_t)number;

	return 0;
}

static int gpio_mount(const struct ocre_vfs_options *options, void **mnt)
{
	static const char *const edges[] = {"rising", "falling", "both", NULL};
	static const gpio_flags_t edge_flags[] = {GPIO_INT_EDGE_TO_ACTIVE, GPIO_INT_EDGE_TO_INACTIVE,
						  GPIO_INT_EDGE_BOTH};
	const char *name = ocre_vfs_option(options, "name");
	const char *output = ocre_vfs_option(options, "out");
	const struct device *port;
	gpio_pin_t pin;
	gpio_flags_t flags;
	gpio_flags_t edge = 0;

	int rc = name ? find_pin_by_name(options, name, &port, &pin, &flags) : find_pin(options, &port, &pin, &flags);
	if (rc) {
		return rc;
	}

	if ((output && *output) || parse_choice(options, "edge", edges, edge_flags, &edge) || (output && edge)) {
		LOG_ERR("A pin can have out, or edge=rising|falling|both, but not both of them");
		return -EINVAL;
	}

	struct gpio_mount *mount = calloc(1, sizeof(*mount));
	if (!mount) {
		return -ENOMEM;
	}

	mount->port = port;
	mount->pin = pin;
	mount->output = output != NULL;
	mount->edge = edge != 0;

	rc = gpio_pin_configure(port, mount->pin, flags | (output ? GPIO_OUTPUT_INACTIVE : GPIO_INPUT));
	if (!rc && edge) {
		rc = start_interrupt(mount, edge);
	}

	if (rc) {
		LOG_ERR("Failed to configure pin %d of '%s': rc=%d", (int)pin, port->name, rc);
		free(mount);
		return rc;
	}

	*mnt = mount;

	return 0;
}

static void gpio_unmount(void *mnt)
{
	struct gpio_mount *mount = mnt;

	if (mount->edge) {
		struct k_work_sync sync;

		gpio_pin_interrupt_configure(mount->port, mount->pin, GPIO_INT_DISABLE);
		gpio_remove_callback(mount->port, &mount->callback);
		k_work_cancel_sync(&mount->work, &sync);
	}

	/* The pin stays as it is. Without a level, what is connected to it could do anything. */

	free(mount);
}

static int gpio_open(void *mnt, const char *path, struct ocre_vfs_file *file)
{
	struct gpio_mount *mount = mnt;

	if (*path) {
		return -ENOTDIR;
	}

	if (!mount->output && (file->flags & OCRE_VFS_WRITE)) {
		return -EACCES;
	}

	struct gpio_file *data = calloc(1, sizeof(*data));
	if (!data) {
		return -ENOMEM;
	}

	data->file = file;
	data->mount = mount;
	file->data = data;

	if (mount->edge) {
		data->seen = atomic_get(&mount->changes);

		k_mutex_lock(&mount->lock, K_FOREVER);
		sys_slist_append(&mount->files, &data->node);
		k_mutex_unlock(&mount->lock);
	}

	return 0;
}

static void gpio_close(struct ocre_vfs_file *file)
{
	struct gpio_file *data = file->data;
	struct gpio_mount *mount = data->mount;

	if (mount->edge) {
		k_mutex_lock(&mount->lock, K_FOREVER);
		sys_slist_find_and_remove(&mount->files, &data->node);
		k_mutex_unlock(&mount->lock);
	}

	free(data);
}

static ssize_t gpio_read(struct ocre_vfs_file *file, void *buffer, size_t size, uint64_t offset)
{
	struct gpio_file *data = file->data;
	struct gpio_mount *mount = data->mount;
	char text[2] = "0\n";

	if (mount->edge) {
		atomic_val_t changes = atomic_get(&mount->changes);

		if (changes == data->seen) {
			return -EAGAIN;
		}

		if (size < sizeof(text)) {
			return -EMSGSIZE;
		}

		data->seen = changes;
		offset = 0;
	}

	if (offset >= sizeof(text)) {
		return 0;
	}

	int level = mount->output ? mount->level : gpio_pin_get(mount->port, mount->pin);
	if (level < 0) {
		return level;
	}

	text[0] += level;
	size = MIN(size, sizeof(text) - (size_t)offset);
	memcpy(buffer, text + offset, size);

	return size;
}

static ssize_t gpio_write(struct ocre_vfs_file *file, const void *buffer, size_t size, uint64_t offset)
{
	const struct gpio_file *data = file->data;
	struct gpio_mount *mount = data->mount;
	char text[8];
	bool level;

	if (size >= sizeof(text)) {
		return -EINVAL;
	}

	memcpy(text, buffer, size);
	text[size] = '\0';
	text[strcspn(text, "\n")] = '\0';

	if (!strcmp(text, "0") || !strcmp(text, "1")) {
		level = text[0] == '1';
	} else if (!strcmp(text, "toggle")) {
		level = !mount->level;
	} else {
		return -EINVAL;
	}

	int rc = gpio_pin_set(mount->port, mount->pin, level);
	if (rc) {
		return rc;
	}

	mount->level = level;

	return size;
}

static int gpio_poll(struct ocre_vfs_file *file, int64_t *timeout)
{
	const struct gpio_file *data = file->data;
	struct gpio_mount *mount = data->mount;

	/* The interrupt calls ocre_vfs_notify() after a change, so there is no timeout */

	if (mount->edge) {
		return atomic_get(&mount->changes) == data->seen ? 0 : OCRE_VFS_READ;
	}

	return OCRE_VFS_READ | (mount->output ? OCRE_VFS_WRITE : 0);
}

static int gpio_stat(void *mnt, const char *path, struct ocre_vfs_stat *st)
{
	const struct gpio_mount *mount = mnt;

	if (*path) {
		return -ENOTDIR;
	}

	if (!mount->edge) {
		st->type = OCRE_VFS_REGULAR_FILE;
		st->size = 2;
	}

	return 0;
}

static const char *const gpio_options[] = {"name", "port", "pin", "out", "low", "pull", "edge", NULL};

const struct ocre_vfs_driver ocre_vfs_gpio_driver = {
	.name = "gpio",
	.options = gpio_options,
	.mount = gpio_mount,
	.unmount = gpio_unmount,
	.open = gpio_open,
	.close = gpio_close,
	.read = gpio_read,
	.write = gpio_write,
	.poll = gpio_poll,
	.stat = gpio_stat,
};
