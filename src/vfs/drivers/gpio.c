/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/platform/gpio.h>

#include "../drivers.h"

/*
 * A pin of the board, as a directory. The content of its files is the logical level, as "0\n" or "1\n".
 *
 * - "value" is a file with the current level. An output is changed by writing "0", "1" or "toggle", and a read returns
 *   the last one that was written.
 * - "edge" only exists with this option. It is a device where each read waits for the next change, and then returns the
 *   level. If there is more than one change between two reads, they are seen as one.
 */

struct gpio_mount {
	struct ocre_platform_gpio *pin;
	bool output;
	bool edge;
	bool level; /* Only for an output */

	/* Only with edge */

	unsigned int changes;	 /* That the files know about, if the platform has a file descriptor for the pin */
	struct gpio_file *files; /* The ones that are open as "edge" */
};

struct gpio_file {
	struct gpio_file *next;
	struct ocre_vfs_file *file;
	struct gpio_mount *mount;

	/* Only for "edge" */

	bool edge;
	bool watched;	   /* ocre_vfs_watch() was called */
	unsigned int seen; /* The number of changes in the last read */
};

/* What is in the directory. "edge" is the last one, because it does not always exist. */

enum type {
	VALUE,
	EDGE,
	DIRECTORY,
};

static const char *const names[] = {"value", "edge"};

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
static int parse_choice(const struct ocre_vfs_options *options, const char *name, const char *const *values,
			struct ocre_error *error)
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

	ocre_error_set(error, OCRE_ERROR_FAILED, "Invalid value for the option '%s': '%s'", name, value);

	return -EINVAL;
}

/* With the option name, the board says everything about the pin. On Linux, it only says which one it is. */
static int parse_pin(const struct ocre_vfs_options *options, struct ocre_platform_gpio_options *pin,
		     struct ocre_error *error)
{
	static const char *const others[] = {
		"port", "pin",
#ifndef CONFIG_OCRE_VFS_GPIO_NAME_OPTIONS
		"low",	"pull",
#endif
		NULL,
	};
	static const char *const pulls[] = {"up", "down", NULL}; /* As in ocre_platform_gpio_pull */
	const char *active_low = ocre_vfs_option(options, "low");
	uint64_t number = 0;

	pin->name = ocre_vfs_option(options, "name");
	pin->port = ocre_vfs_option(options, "port");

	for (int i = 0; pin->name && others[i]; i++) {
		if (ocre_vfs_option(options, others[i])) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "The option '%s' is not possible together with name",
				       others[i]);
			return -EINVAL;
		}
	}

	if ((!pin->name && (!pin->port || !ocre_vfs_option(options, "pin"))) || (active_low && *active_low)) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "The pin is given by name=NAME, or by port=LABEL, pin=NUMBER, low and pull=up|down");
		return -EINVAL;
	}

	int pull = parse_choice(options, "pull", pulls, error);
	if (pull < 0 || ocre_vfs_option_number(options, "pin", 0, UINT32_MAX, &number, error)) {
		return -EINVAL;
	}

	pin->number = (uint32_t)number;
	pin->active_low = active_low != NULL;
	pin->pull = (enum ocre_platform_gpio_pull)pull;

	return 0;
}

#ifdef CONFIG_OCRE_VFS_CONFLICT
static int gpio_conflict(const struct ocre_vfs_options *options, const struct ocre_vfs_options *other,
			 struct ocre_error *error)
{
	struct ocre_platform_gpio_options pin = {0};
	struct ocre_platform_gpio_options other_pin = {0};

	if (parse_pin(options, &pin, NULL) || parse_pin(other, &other_pin, NULL)) {
		return 0;
	}

	return ocre_platform_gpio_conflict(&pin, &other_pin, error);
}
#endif

static int gpio_mount(const struct ocre_vfs_options *options, void **mnt, struct ocre_error *error)
{
	static const char *const edges[] = {"rising", "falling", "both", NULL}; /* As in ocre_platform_gpio_edge */
	const char *output = ocre_vfs_option(options, "out");
	struct ocre_platform_gpio_options pin = {.output = output != NULL, .changed = notify_files};

	int rc = parse_pin(options, &pin, error);
	if (rc) {
		return rc;
	}

	int edge = parse_choice(options, "edge", edges, error);
	if (edge < 0 || (output && (*output || edge))) {
		ocre_error_set(
			error, OCRE_ERROR_FAILED,
			"A pin can have out, which has no value, or edge=rising|falling|both, but not both of them");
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

	rc = ocre_platform_gpio_open(&pin, &mount->pin, error);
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

/* Returns a negative errno value if there is no such file */
static int find_type(const struct gpio_mount *mount, const char *path)
{
	if (!*path) {
		return DIRECTORY;
	}

	if (!strcmp(path, names[VALUE])) {
		return VALUE;
	}

	return mount->edge && !strcmp(path, names[EDGE]) ? EDGE : -ENOENT;
}

static int gpio_open(void *mnt, const char *path, struct ocre_vfs_file *file)
{
	struct gpio_mount *mount = mnt;

	const int type = find_type(mount, path);
	if (type < 0) {
		return type;
	}

	if (type == DIRECTORY) {
		return -EISDIR;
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
	data->edge = type == EDGE;
	file->data = data;

	if (data->edge) {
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

	if (data->edge) {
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

	if (data->edge) {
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

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static ssize_t gpio_write(struct ocre_vfs_file *file, const void *buffer, size_t size, uint64_t offset)
{
	const struct gpio_file *data = file->data;
	struct gpio_mount *mount = data->mount;
	char text[8];
	bool level;

	const ssize_t done = ocre_vfs_first_line(buffer, size, text, sizeof(text));
	if (done < 0) {
		return done;
	}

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

	return done;
}

static int gpio_poll(struct ocre_vfs_file *file, int64_t *timeout)
{
	struct gpio_file *data = file->data;
	struct gpio_mount *mount = data->mount;

	if (data->edge) {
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

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static int gpio_stat(void *mnt, const char *path, struct ocre_vfs_stat *st)
{
	const int type = find_type(mnt, path);

	if (type < 0) {
		return type;
	}

	if (type == DIRECTORY) {
		st->type = OCRE_VFS_DIRECTORY;
	} else if (type == VALUE) {
		st->type = OCRE_VFS_REGULAR_FILE;
		st->size = 2;
	}

	return 0;
}

static int gpio_readdir(void *mnt, const char *path, unsigned int index, char *name, size_t size)
{
	const struct gpio_mount *mount = mnt;
	const int type = find_type(mount, path);

	if (type != DIRECTORY) {
		return type < 0 ? type : -ENOTDIR;
	}

	if (index > (mount->edge ? EDGE : VALUE)) {
		return -ENOENT;
	}

	return snprintf(name, size, "%s", names[index]) < (int)size ? 0 : -ENAMETOOLONG;
}

static const char *const gpio_protocols[] = {"pin", NULL};

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static const char *gpio_protocol(void *mnt)
{
	const struct gpio_mount *mount = mnt;

	return mount->output ? "pin,out" : mount->edge ? "pin,in,edge" : "pin,in";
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
	.readdir = gpio_readdir,
	.protocols = gpio_protocols,
	.protocol = gpio_protocol,
#ifdef CONFIG_OCRE_VFS_CONFLICT
	.conflict = gpio_conflict,
#endif
};
