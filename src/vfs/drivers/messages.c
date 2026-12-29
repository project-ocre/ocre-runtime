/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/platform/config.h>

#include "../drivers.h"
#include "bus.h"
#include "messages.h"

/*
 * Messages between containers. A topic is a file: everybody who has it open for reading gets what others write to it.
 * With the option "topic" the mount is this file. Without it, it is a directory, where each name is a topic.
 *
 * One write is one message, and one read too. Who writes never waits: if a reader is too slow, it loses its oldest
 * messages. With the option "lost", it knows how many.
 */

/* In the directory of a bus, the messages of all its topics. It cannot be the name of a topic, because of the dot. */

#define ALL ".all"

struct messages_mount {
	struct ocre_vfs_bus bus;
	char *topic; /* NULL if it is a directory */
	bool read_only;
	bool write_only;
	bool tell_lost;

	/* The topics that were in use when somebody started to list them */

	char **names;
	size_t count;
};

struct messages_file {
	const struct messages_mount *mount;
	struct ocre_vfs_member *member;
	char *topic; /* NULL for ALL */
};

static void forget_names(struct messages_mount *mount)
{
	for (size_t i = 0; i < mount->count; i++) {
		free(mount->names[i]);
	}

	free(mount->names);
	mount->names = NULL;
	mount->count = 0;
}

static void messages_unmount(void *mnt)
{
	struct messages_mount *mount = mnt;

	forget_names(mount);
	ocre_vfs_bus_deinit(&mount->bus);
	free(mount->topic);
	free(mount);
}

static int messages_mount(const struct ocre_vfs_options *options, void **mnt, struct ocre_error *error)
{
	const char *topic = ocre_vfs_option(options, "topic");
	const char *read_only = ocre_vfs_option(options, "ro");
	const char *write_only = ocre_vfs_option(options, "wo");

	const char *lost = ocre_vfs_option(options, "lost");

	if ((read_only && *read_only) || (write_only && *write_only) || (lost && *lost) ||
	    (write_only && (read_only || lost))) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "The options are topic=NAME, bus=NAME, and wo or any of ro and lost");
		return -EINVAL;
	}

	if (topic && ocre_vfs_bus_check_name(topic)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Invalid name of a topic: '%s'", topic);
		return -EINVAL;
	}

	struct messages_mount *mount = calloc(1, sizeof(*mount));
	if (!mount) {
		return -ENOMEM;
	}

	mount->read_only = read_only != NULL;
	mount->write_only = write_only != NULL;
	mount->tell_lost = lost != NULL;

	int rc = ocre_vfs_bus_init(&mount->bus, options, error);
	if (!rc && topic) {
		mount->topic = strdup(topic);
		rc = mount->topic ? 0 : -ENOMEM;
	}

	if (rc) {
		messages_unmount(mount);
		return rc;
	}

	*mnt = mount;

	return 0;
}

/* Finds what is in a path. topic is NULL for ALL. */

static int find_topic(const struct messages_mount *mount, const char *path, const char **topic)
{
	if (mount->topic) {
		*topic = mount->topic;
		return *path ? -ENOTDIR : 0;
	}

	if (strchr(path, '/')) {
		return -ENOTDIR;
	}

	if (!strcmp(path, ALL)) {
		/* It would tell the names of the topics */

		*topic = NULL;
		return mount->write_only ? -ENOENT : 0;
	}

	*topic = path;

	return ocre_vfs_bus_check_name(path);
}

static int messages_open(void *mnt, const char *path, struct ocre_vfs_file *file)
{
	const struct messages_mount *mount = mnt;
	const char *topic;
	int rc = find_topic(mount, path, &topic);

	if (rc) {
		return rc;
	}

	/* The same error as for the other drivers with this option */

	if ((file->flags & OCRE_VFS_WRITE) && mount->read_only) {
		return -EROFS;
	}

	if (((file->flags & OCRE_VFS_READ) && mount->write_only) || ((file->flags & OCRE_VFS_WRITE) && !topic)) {
		return -EACCES;
	}

	struct messages_file *data = calloc(1, sizeof(*data));
	if (!data) {
		return -ENOMEM;
	}

	data->mount = mount;
	data->topic = topic ? strdup(topic) : NULL;
	rc = topic && !data->topic ? -ENOMEM : 0;

	if (!rc) {
		rc = ocre_vfs_messages_join(mount->bus.directory, topic, mount->tell_lost, file, &data->member);
	}

	if (rc) {
		free(data->topic);
		free(data);
		return rc;
	}

	file->data = data;

	return 0;
}

static void messages_close(struct ocre_vfs_file *file)
{
	struct messages_file *data = file->data;

	ocre_vfs_messages_leave(data->member);
	free(data->topic);
	free(data);
}

ssize_t ocre_vfs_messages_copy(void *buffer, size_t size, const char *data, size_t data_size, bool has_topic,
			       const uint32_t *lost)
{
	char line[12];
	char *out = buffer;
	size_t line_size = 0;
	size_t first = 0; /* What is before the line */

	if (lost) {
		const char *end = has_topic ? memchr(data, '\n', data_size) : NULL;

		first = end ? (size_t)(end - data) + 1 : 0;
		line_size = (size_t)snprintf(line, sizeof(line), "%lu\n", (unsigned long)*lost);
	}

	if (data_size + line_size > size) {
		return -EMSGSIZE;
	}

	memcpy(out, data, first);
	memcpy(out + first, line, line_size);
	memcpy(out + first + line_size, data + first, data_size - first);

	return (ssize_t)(data_size + line_size);
}

static ssize_t messages_read(struct ocre_vfs_file *file, void *buffer, size_t size, uint64_t offset)
{
	const struct messages_file *data = file->data;

	return ocre_vfs_messages_receive(data->member, buffer, size);
}

static ssize_t messages_write(struct ocre_vfs_file *file, const void *buffer, size_t size, uint64_t offset)
{
	const struct messages_file *data = file->data;

	if (size > CONFIG_OCRE_VFS_MESSAGES_SIZE) {
		return -EMSGSIZE;
	}

	int rc = ocre_vfs_messages_send(data->mount->bus.directory, data->topic, buffer, size);

	return rc ? rc : (ssize_t)size;
}

static int messages_poll(struct ocre_vfs_file *file, int64_t *timeout)
{
	const struct messages_file *data = file->data;
	int events = file->flags & OCRE_VFS_WRITE;

	if ((file->flags & OCRE_VFS_READ) && ocre_vfs_messages_poll(data->member, timeout)) {
		events |= OCRE_VFS_READ;
	}

	return events;
}

static int messages_stat(void *mnt, const char *path, struct ocre_vfs_stat *st)
{
	const struct messages_mount *mount = mnt;
	const char *topic;

	if (!mount->topic && !*path) {
		st->type = OCRE_VFS_DIRECTORY;
		return 0;
	}

	/* The same for all the names, because all of them can be opened. It must not tell who uses them. */

	return find_topic(mount, path, &topic);
}

/* Keeps them in order, to find the ones that are repeated */

static int add_name(void *arg, const char *name)
{
	struct messages_mount *mount = arg;
	size_t first = 0;
	size_t last = mount->count;

	while (first < last) {
		size_t middle = first + (last - first) / 2;
		int order = strcmp(name, mount->names[middle]);

		if (!order) {
			return 0;
		}

		if (order < 0) {
			last = middle;
		} else {
			first = middle + 1;
		}
	}

	char **names = realloc(mount->names, (mount->count + 1) * sizeof(*names));
	if (!names) {
		return -ENOMEM;
	}

	mount->names = names;

	char *copy = strdup(name);
	if (!copy) {
		return -ENOMEM;
	}

	memmove(names + first + 1, names + first, (mount->count - first) * sizeof(*names));
	names[first] = copy;
	mount->count++;

	return 0;
}

static int messages_readdir(void *mnt, const char *path, unsigned int index, char *name, size_t size)
{
	struct messages_mount *mount = mnt;

	if (mount->topic || *path) {
		return -ENOTDIR;
	}

	if (mount->write_only) {
		return -EACCES;
	}

	/* The list does not change until the last index. It is the one of the mount, because the driver does not know
	 * which open directory asks. So two lists of the same directory at the same time, in one container, share it:
	 * the second one replaces what the first one reads, which can then skip or repeat a name.
	 */

	if (!index) {
		forget_names(mount);

		int rc = ocre_vfs_messages_list(mount->bus.directory, add_name, mount);
		if (rc) {
			return rc;
		}
	}

	if (index >= mount->count) {
		return -ENOENT;
	}

	return snprintf(name, size, "%s", mount->names[index]) < (int)size ? 0 : -ENAMETOOLONG;
}

static const char *const messages_protocols[] = {"topic", "topics", NULL};

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static const char *messages_protocol(void *mnt)
{
	const struct messages_mount *mount = mnt;

	if (mount->write_only) {
		return mount->topic ? "topic,wo" : "topics,wo";
	}

	if (mount->read_only) {
		if (mount->tell_lost) {
			return mount->topic ? "topic,ro,lost" : "topics,ro,lost";
		}

		return mount->topic ? "topic,ro" : "topics,ro";
	}

	if (mount->tell_lost) {
		return mount->topic ? "topic,lost" : "topics,lost";
	}

	return mount->topic ? "topic" : "topics";
}

static const char *const messages_options[] = {"topic", "bus", "ro", "wo", "lost", NULL};

const struct ocre_vfs_driver ocre_vfs_messages_driver = {
	.name = "messages",
	.options = messages_options,
	.mount = messages_mount,
	.unmount = messages_unmount,
	.open = messages_open,
	.close = messages_close,
	.read = messages_read,
	.write = messages_write,
	.poll = messages_poll,
	.stat = messages_stat,
	.readdir = messages_readdir,
	.protocols = messages_protocols,
	.protocol = messages_protocol,
};
