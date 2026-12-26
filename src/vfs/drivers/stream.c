/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/platform/config.h>
#include <ocre/platform/log.h>

#include "../drivers.h"
#include "bus.h"
#include "stream.h"

LOG_MODULE_REGISTER(vfs_stream, CONFIG_OCRE_LOG_LEVEL);

/*
 * Connections between containers. With the option "server", the file is a server: accept() gives a new file for each
 * client. Without it, open() connects to the server with this name.
 *
 * Nothing is dropped: who writes waits if the other side is slower. With the option "packet", one write is one packet,
 * and one read too.
 */

struct stream_mount {
	struct ocre_vfs_bus bus;
	char *name;
	bool server;
	bool packet;
};

struct stream_file {
	const struct stream_mount *mount;
	struct ocre_vfs_stream *stream;
	bool listening;
	int state; /* 0 if it is connected or listening, -EAGAIN if it waits for this, or why it failed */
};

static void stream_unmount(void *mnt)
{
	struct stream_mount *mount = mnt;

	ocre_vfs_bus_deinit(&mount->bus);
	free(mount->name);
	free(mount);
}

static int stream_mount(const struct ocre_vfs_options *options, void **mnt)
{
	const char *name = ocre_vfs_option(options, "name");
	const char *server = ocre_vfs_option(options, "server");
	const char *packet = ocre_vfs_option(options, "packet");

	if (!name || (server && *server) || (packet && *packet)) {
		LOG_ERR("The options are name=NAME, bus=NAME, server and packet, and the name is needed");
		return -EINVAL;
	}

	if (ocre_vfs_bus_check_name(name)) {
		LOG_ERR("Invalid name of a stream: '%s'", name);
		return -EINVAL;
	}

	struct stream_mount *mount = calloc(1, sizeof(*mount));
	if (!mount) {
		return -ENOMEM;
	}

	mount->server = server != NULL;
	mount->packet = packet != NULL;

	int rc = ocre_vfs_bus_init(&mount->bus, options);
	if (!rc) {
		mount->name = strdup(name);
		rc = mount->name ? 0 : -ENOMEM;
	}

	if (rc) {
		stream_unmount(mount);
		return rc;
	}

	*mnt = mount;

	return 0;
}

/* 0 if it is connected, or what the functions of the driver have to return. If the container did not want to wait in
 * open(), this continues. */

static int check_connection(struct ocre_vfs_file *file)
{
	struct stream_file *data = file->data;

	if (data->listening) {
		return -ENOTCONN;
	}

	if (data->state == -EAGAIN) {
		data->state = ocre_vfs_stream_connect(data->mount->bus.directory, data->mount->name,
						      data->mount->packet, file, &data->stream);
	}

	return data->state;
}

static int stream_open(void *mnt, const char *path, struct ocre_vfs_file *file)
{
	const struct stream_mount *mount = mnt;

	if (file->data) {
		return check_connection(file);
	}

	if (*path) {
		return -ENOTDIR;
	}

	struct stream_file *data = calloc(1, sizeof(*data));
	if (!data) {
		return -ENOMEM;
	}

	data->mount = mount;
	data->listening = mount->server;

	int rc = mount->server
			 ? ocre_vfs_stream_listen(mount->bus.directory, mount->name, mount->packet, file, &data->stream)
			 : ocre_vfs_stream_connect(mount->bus.directory, mount->name, mount->packet, file,
						   &data->stream);

	if (rc && rc != -EAGAIN) {
		if (data->stream) {
			ocre_vfs_stream_close(data->stream);
		}

		free(data);
		return rc;
	}

	data->state = rc;
	file->data = data;

	return rc;
}

static void stream_close(struct ocre_vfs_file *file)
{
	struct stream_file *data = file->data;

	ocre_vfs_stream_close(data->stream);
	free(data);
}

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static int stream_accept(struct ocre_vfs_file *file, struct ocre_vfs_file *client)
{
	const struct stream_file *server = file->data;

	if (!server->listening) {
		return -EINVAL;
	}

	/* Before the client leaves the queue, so it is not lost */

	struct stream_file *data = calloc(1, sizeof(*data));
	if (!data) {
		return -ENOMEM;
	}

	int rc = ocre_vfs_stream_accept(server->stream, client, &data->stream);
	if (rc) {
		free(data);
		return rc;
	}

	data->mount = server->mount;
	client->data = data;

	return 0;
}

static ssize_t stream_read(struct ocre_vfs_file *file, void *buffer, size_t size, uint64_t offset)
{
	const struct stream_file *data = file->data;
	int rc = check_connection(file);

	return rc ? rc : ocre_vfs_stream_read(data->stream, buffer, size);
}

static ssize_t stream_write(struct ocre_vfs_file *file, const void *buffer, size_t size, uint64_t offset)
{
	const struct stream_file *data = file->data;
	int rc = check_connection(file);

	if (rc) {
		return rc;
	}

	if (data->mount->packet && size > CONFIG_OCRE_VFS_STREAM_SIZE) {
		return -EMSGSIZE;
	}

	return ocre_vfs_stream_write(data->stream, buffer, size);
}

static int stream_poll(struct ocre_vfs_file *file, int64_t *timeout)
{
	const struct stream_file *data = file->data;
	int rc = data->listening ? 0 : check_connection(file);

	if (rc && rc != -EAGAIN) {
		/* The next read or write tells why */

		return OCRE_VFS_READ | OCRE_VFS_WRITE | OCRE_VFS_HANGUP;
	}

	return ocre_vfs_stream_poll(data->stream, timeout);
}

static int stream_shutdown(struct ocre_vfs_file *file, int how)
{
	const struct stream_file *data = file->data;

	if (data->listening || data->state) {
		return -ENOTCONN;
	}

	return how ? ocre_vfs_stream_shutdown(data->stream, how) : -EINVAL;
}

static int stream_stat(void *mnt, const char *path, struct ocre_vfs_stat *st)
{
	st->type = OCRE_VFS_SOCKET_STREAM;

	return *path ? -ENOTDIR : 0;
}

static const char *const stream_options[] = {"name", "bus", "server", "packet", NULL};

const struct ocre_vfs_driver ocre_vfs_stream_driver = {
	.name = "stream",
	.options = stream_options,
	.mount = stream_mount,
	.unmount = stream_unmount,
	.open = stream_open,
	.close = stream_close,
	.read = stream_read,
	.write = stream_write,
	.poll = stream_poll,
	.accept = stream_accept,
	.shutdown = stream_shutdown,
	.stat = stream_stat,
};
