/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/platform/config.h>
#include <ocre/platform/gpio.h>
#include <ocre/platform/log.h>

#include "../drivers.h"

LOG_MODULE_REGISTER(vfs_gpio, CONFIG_OCRE_LOG_LEVEL);

/*
 * A pin of the board. The content is the logical level, as "0\n" or "1\n".
 *
 * - An output is changed by writing "0", "1" or "toggle". A read returns the last one that was written.
 * - An input without the option edge is a file with the current level.
 * - With edge, it is a device where each read waits for the next change, and then returns the level. If there is more
 *   than one change between two reads, they are seen as one.
 */

struct gpio_mount {
	struct ocre_platform_gpio *pin;
	bool output;
	bool edge;
	bool level; /* Only for an output */

	/* Only with edge */

	unsigned int changes; /* That the files know about, if the platform has a file descriptor for the pin */
	struct gpio_file *files;
};

struct gpio_file {
	struct gpio_file *next;
	struct ocre_vfs_file *file;
	struct gpio_mount *mount;
	unsigned int seen; /* The number of changes in the last read */
	bool watched;	   /* ocre_vfs_watch() was called */
};

/* Protects the lists of files of all the pins, because the platform can call notify_files() at any time. While it is
 * held, it is allowed to call ocre_vfs_notify().
 */

static pthread_mutex_t files_lock = PTHREAD_MUTEX_INITIALIZER;

static void notify_files(void *arg)
{
	struct gpio_mount *mount = arg;

	pthread_mutex_lock(&files_lock);

	for (struct gpio_file *data = mount->files; data; data = data->next) {
		ocre_vfs_notify(data->file);
	}

	pthread_mutex_unlock(&files_lock);
}

/* With a file descriptor, the first one who gets here takes the event from it. So tell the other files. */
static unsigned int count_changes(struct gpio_mount *mount, int *fd)
{
	unsigned int changes = ocre_platform_gpio_changes(mount->pin, fd);

	if (*fd >= 0 && changes != mount->changes) {
		mount->changes = changes;
		notify_files(mount);
	}

	return changes;
}

/* The result is the number of the value, from 1, or 0 if the option was not given. -EINVAL if it has another value. */
static int parse_choice(const struct ocre_vfs_options *options, const char *name, const char *const *values)
{
	const char *value = ocre_vfs_option(options, name);

	if (!value) {
		return 0;
	}

	for (int i = 0; values[i]; i++) {
		if (!strcmp(values[i], value)) {
			return i + 1;
		}
	}

	LOG_ERR("Invalid value for the option '%s': '%s'", name, value);

	return -EINVAL;
}

/* With the option name, the board says everything about the pin */
static int parse_pin(const struct ocre_vfs_options *options, struct ocre_platform_gpio_options *pin)
{
	static const char *const others[] = {"port", "pin", "low", "pull", NULL};
	static const char *const pulls[] = {"up", "down", NULL}; /* As in ocre_platform_gpio_pull */
	const char *active_low = ocre_vfs_option(options, "low");
	uint64_t number = 0;

	pin->name = ocre_vfs_option(options, "name");
	pin->port = ocre_vfs_option(options, "port");

	for (int i = 0; pin->name && others[i]; i++) {
		if (ocre_vfs_option(options, others[i])) {
			LOG_ERR("The option '%s' is not possible together with name", others[i]);
			return -EINVAL;
		}
	}

	if (pin->name) {
		return 0;
	}

	if (!pin->port || !ocre_vfs_option(options, "pin") || (active_low && *active_low)) {
		LOG_ERR("The pin is given by name=NAME, or by port=LABEL, pin=NUMBER, low and pull=up|down");
		return -EINVAL;
	}

	int pull = parse_choice(options, "pull", pulls);
	if (pull < 0 || ocre_vfs_option_number(options, "pin", 0, UINT32_MAX, &number)) {
		return -EINVAL;
	}

	pin->number = (uint32_t)number;
	pin->active_low = active_low != NULL;
	pin->pull = (enum ocre_platform_gpio_pull)pull;

	return 0;
}

static int gpio_mount(const struct ocre_vfs_options *options, void **mnt)
{
	static const char *const edges[] = {"rising", "falling", "both", NULL}; /* As in ocre_platform_gpio_edge */
	const char *output = ocre_vfs_option(options, "out");
	struct ocre_platform_gpio_options pin = {.output = output != NULL, .changed = notify_files};

	int rc = parse_pin(options, &pin);
	if (rc) {
		return rc;
	}

	int edge = parse_choice(options, "edge", edges);
	if (edge < 0 || (output && (*output || edge))) {
		LOG_ERR("A pin can have out, or edge=rising|falling|both, but not both of them");
		return -EINVAL;
	}

	struct gpio_mount *mount = calloc(1, sizeof(*mount));
	if (!mount) {
		return -ENOMEM;
	}

	mount->output = pin.output;
	mount->edge = edge != 0;
	pin.edge = (enum ocre_platform_gpio_edge)edge;
	pin.arg = mount;

	rc = ocre_platform_gpio_open(&pin, &mount->pin);
	if (rc) {
		free(mount);
		return rc;
	}

	*mnt = mount;

	return 0;
}

static void gpio_unmount(void *mnt)
{
	struct gpio_mount *mount = mnt;

	/* The pin stays as it is. Without a level, what is connected to it could do anything. */

	ocre_platform_gpio_close(mount->pin);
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
		int fd;

		data->seen = count_changes(mount, &fd);

		pthread_mutex_lock(&files_lock);
		data->next = mount->files;
		mount->files = data;
		pthread_mutex_unlock(&files_lock);
	}

	return 0;
}

static void gpio_close(struct ocre_vfs_file *file)
{
	struct gpio_file *data = file->data;
	struct gpio_mount *mount = data->mount;

	if (mount->edge) {
		/* Not always, because on Zephyr each lock comes from a small pool, also the one of this function */

		if (data->watched) {
			ocre_vfs_unwatch(file);
		}

		pthread_mutex_lock(&files_lock);

		struct gpio_file **position = &mount->files;
		while (*position != data) {
			position = &(*position)->next;
		}
		*position = data->next;

		pthread_mutex_unlock(&files_lock);
	}

	free(data);
}

static ssize_t gpio_read(struct ocre_vfs_file *file, void *buffer, size_t size, uint64_t offset)
{
	struct gpio_file *data = file->data;
	struct gpio_mount *mount = data->mount;
	char text[2] = "0\n";

	if (mount->edge) {
		int fd;
		unsigned int changes = count_changes(mount, &fd);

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

	int level = mount->output ? mount->level : ocre_platform_gpio_get(mount->pin);
	if (level < 0) {
		return level;
	}

	text[0] += level;
	if (size > sizeof(text) - (size_t)offset) {
		size = sizeof(text) - (size_t)offset;
	}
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

	int rc = ocre_platform_gpio_set(mount->pin, level);
	if (rc) {
		return rc;
	}

	mount->level = level;

	return size;
}

static int gpio_poll(struct ocre_vfs_file *file, int64_t *timeout)
{
	struct gpio_file *data = file->data;
	struct gpio_mount *mount = data->mount;

	if (mount->edge) {
		int fd;

		if (count_changes(mount, &fd) != data->seen) {
			return OCRE_VFS_READ;
		}

		/* Without a file descriptor, the platform calls notify_files() after a change */

		if (fd >= 0) {
			data->watched = true;
			ocre_vfs_watch(file, fd, OCRE_VFS_READ, timeout);
		}

		return 0;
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
