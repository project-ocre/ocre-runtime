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

#include "../drivers.h"
#include "bus.h"
#include "stream.h"

/*
 * Connections between containers, with two drivers:
 *
 * - stream: with the option "server", the file is a server, and accept() gives a new file for each client. Without it,
 *   open() connects to the server with this name.
 * - pipe: always between two containers. Both sides are the same, and none of them waits for the other one in open().
 *
 * Nothing is dropped: who writes waits if the other side is slower. With the option "packet", one write is one packet,
 * and one read too.
 */

struct stream_mount {
	struct ocre_vfs_bus bus;
	char *name;
	enum ocre_vfs_stream_role role;
	bool packet;
	bool read_only;	 /* Only for a pipe */
	bool write_only; /* The same */
};

struct stream_file {
	const struct stream_mount *mount;
	struct ocre_vfs_stream *stream;
	enum ocre_vfs_stream_role role;
	int state; /* 0 if it is connected or listening, -EAGAIN if it waits for this, or why it failed */
};

static void stream_unmount(void *mnt)
{
	struct stream_mount *mount = mnt;

	ocre_vfs_bus_deinit(&mount->bus);
	free(mount->name);
	free(mount);
}

/* The options have already been checked, except the name and the bus */

static int create_mount(const struct ocre_vfs_options *options, enum ocre_vfs_stream_role role, void **mnt,
			struct ocre_error *error)
{
	const char *name = ocre_vfs_option(options, "name");

	if (ocre_vfs_bus_check_name(name)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Invalid name of a connection: '%s'", name);
		return -EINVAL;
	}

	struct stream_mount *mount = calloc(1, sizeof(*mount));
	if (!mount) {
		return -ENOMEM;
	}

	mount->role = role;
	mount->packet = ocre_vfs_option(options, "packet") != NULL;
	mount->read_only = ocre_vfs_option(options, "ro") != NULL;
	mount->write_only = ocre_vfs_option(options, "wo") != NULL;

	int rc = ocre_vfs_bus_init(&mount->bus, options, error);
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

static bool has_value(const char *option)
{
	return option && *option;
}

static int stream_mount(const struct ocre_vfs_options *options, void **mnt, struct ocre_error *error)
{
	const char *server = ocre_vfs_option(options, "server");

	if (!ocre_vfs_option(options, "name") || has_value(server) || has_value(ocre_vfs_option(options, "packet"))) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "The options are name=NAME, bus=NAME, server and packet, and the name is needed");
		return -EINVAL;
	}

	return create_mount(options, server ? OCRE_VFS_STREAM_SERVER : OCRE_VFS_STREAM_CLIENT, mnt, error);
}

static int pipe_mount(const struct ocre_vfs_options *options, void **mnt, struct ocre_error *error)
{
	const char *read_only = ocre_vfs_option(options, "ro");
	const char *write_only = ocre_vfs_option(options, "wo");

	if (!ocre_vfs_option(options, "name") || has_value(read_only) || has_value(write_only) ||
	    has_value(ocre_vfs_option(options, "packet")) || (read_only && write_only)) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "The options are name=NAME, bus=NAME, packet, and ro or wo, and the name is needed");
		return -EINVAL;
	}

	return create_mount(options, OCRE_VFS_STREAM_PIPE, mnt, error);
}

/* 0 if it is connected, or what the functions of the driver have to return. If the container did not want to wait in
 * open(), this continues. */

static int check_connection(struct ocre_vfs_file *file)
{
	struct stream_file *data = file->data;
	const struct stream_mount *mount = data->mount;

	if (data->state == -EAGAIN) {
		data->state = ocre_vfs_stream_open(mount->bus.directory, mount->name, data->role, mount->packet, file,
						   &data->stream);
	}

	return data->state;
}

static void stream_close(struct ocre_vfs_file *file)
{
	struct stream_file *data = file->data;

	if (data->stream) {
		ocre_vfs_stream_close(data->stream);
	}

	free(data);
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

	/* The same error as for the other drivers with this option */

	if ((file->flags & OCRE_VFS_WRITE) && mount->read_only) {
		return -EROFS;
	}

	if ((file->flags & OCRE_VFS_READ) && mount->write_only) {
		return -EACCES;
	}

	struct stream_file *data = calloc(1, sizeof(*data));
	if (!data) {
		return -ENOMEM;
	}

	data->mount = mount;
	data->role = mount->role;
	data->state = -EAGAIN;
	file->data = data;

	int rc = check_connection(file);

	if (rc && rc != -EAGAIN) {
		/* close() is not called for it */

		stream_close(file);
		file->data = NULL;
	}

	return rc;
}

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static int stream_accept(struct ocre_vfs_file *file, struct ocre_vfs_file *client)
{
	const struct stream_file *server = file->data;

	if (server->role != OCRE_VFS_STREAM_SERVER) {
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
	data->role = OCRE_VFS_STREAM_CLIENT;
	client->data = data;

	return 0;
}

static int check_transfer(struct ocre_vfs_file *file)
{
	const struct stream_file *data = file->data;

	return data->role == OCRE_VFS_STREAM_SERVER ? -ENOTCONN : check_connection(file);
}

static ssize_t stream_read(struct ocre_vfs_file *file, void *buffer, size_t size, uint64_t offset)
{
	const struct stream_file *data = file->data;
	int rc = check_transfer(file);

	return rc ? rc : ocre_vfs_stream_read(data->stream, buffer, size);
}

static ssize_t stream_write(struct ocre_vfs_file *file, const void *buffer, size_t size, uint64_t offset)
{
	const struct stream_file *data = file->data;
	int rc = check_transfer(file);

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
	int rc = check_connection(file);

	if (rc && rc != -EAGAIN) {
		/* The next read or write tells why */

		return OCRE_VFS_READ | OCRE_VFS_WRITE | OCRE_VFS_HANGUP;
	}

	return ocre_vfs_stream_poll(data->stream, timeout);
}

static int stream_shutdown(struct ocre_vfs_file *file, int how)
{
	const struct stream_file *data = file->data;

	if (data->role == OCRE_VFS_STREAM_SERVER || data->state) {
		return -ENOTCONN;
	}

	return how ? ocre_vfs_stream_shutdown(data->stream, how) : -EINVAL;
}

static int stream_stat(void *mnt, const char *path, struct ocre_vfs_stat *st)
{
	st->type = OCRE_VFS_SOCKET_STREAM;

	return *path ? -ENOTDIR : 0;
}

static const char *const stream_protocols[] = {"connection", "server", "packets", "packet-server", NULL};

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static const char *stream_protocol(void *mnt)
{
	const struct stream_mount *mount = mnt;

	if (mount->role == OCRE_VFS_STREAM_SERVER) {
		return mount->packet ? "packet-server" : "server,half-close";
	}

	return mount->packet ? "packets" : "connection,half-close";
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
	.protocols = stream_protocols,
	.protocol = stream_protocol,
};

static const char *const pipe_protocols[] = {"connection", "packets", NULL};

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static const char *pipe_protocol(void *mnt)
{
	const struct stream_mount *mount = mnt;

	if (mount->read_only) {
		return mount->packet ? "packets,ro" : "connection,ro";
	}

	if (mount->write_only) {
		return mount->packet ? "packets,wo" : "connection,wo";
	}

	return mount->packet ? "packets" : "connection,half-close";
}

static const char *const pipe_options[] = {"name", "bus", "packet", "ro", "wo", NULL};

const struct ocre_vfs_driver ocre_vfs_pipe_driver = {
	.name = "pipe",
	.options = pipe_options,
	.mount = pipe_mount,
	.unmount = stream_unmount,
	.open = stream_open,
	.close = stream_close,
	.read = stream_read,
	.write = stream_write,
	.poll = stream_poll,
	.shutdown = stream_shutdown,
	.stat = stream_stat,
	.protocols = pipe_protocols,
	.protocol = pipe_protocol,
};
