/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_VFS_MESSAGES_H
#define OCRE_VFS_MESSAGES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <ocre/platform/config.h>
#include <ocre/vfs.h>

#include "bus.h"

/*
 * How the messages get from one container to the others. There are two ways: on Linux the containers are in different
 * processes, so it is in src/platform/posix/vfs. On Zephyr and NuttX everything is in the memory of one process.
 *
 * Each open file is a member of a topic. If it was opened for reading, it has a queue with room for
 * CONFIG_OCRE_VFS_MESSAGES_QUEUE messages. When it is full, the oldest one is lost.
 *
 * The functions return a negative errno value on failure.
 */

struct ocre_vfs_member;

/* What is sent to a member: the topic in the first line, if it reads all of them, and the message */

#define OCRE_VFS_MESSAGES_LINE_MAX  (OCRE_VFS_BUS_NAME_MAX + 1)
#define OCRE_VFS_MESSAGES_TOTAL_MAX (OCRE_VFS_MESSAGES_LINE_MAX + CONFIG_OCRE_VFS_MESSAGES_SIZE)

/* Adds a member, for open(). It is a reader if the file is open for reading. Otherwise it only shows that somebody has
 * the topic open.
 *
 * directory is the one of the bus. It has to stay valid until the member leaves. If topic is NULL, the member gets the
 * messages of all the topics, with their name in the first line. With tell_lost, the next line is how many messages
 * this member lost since it received the last one. */

int ocre_vfs_messages_join(const char *directory, const char *topic, bool tell_lost, struct ocre_vfs_file *file,
			   struct ocre_vfs_member **member);

/* Removes a member, for close(), with the messages that it did not receive. After this, nobody uses its file anymore.
 */

void ocre_vfs_messages_leave(struct ocre_vfs_member *member);

/* Gives a message to all the members that read this topic, without waiting for them. Without any, this is a success.
 * If it fails for some of them, the others still get it. */

int ocre_vfs_messages_send(const char *directory, const char *topic, const void *data, size_t size);

/* Gets the next message, or -EAGAIN if there is none. If it does not fit, fails with -EMSGSIZE and keeps it. */

ssize_t ocre_vfs_messages_receive(struct ocre_vfs_member *member, void *buffer, size_t size);

/* Tells if there is something to receive. If not, ocre_vfs_notify() is called when there is. timeout is the one of
 * poll(). */

bool ocre_vfs_messages_poll(struct ocre_vfs_member *member, int64_t *timeout);

/* Calls add() with each topic that somebody has open, for reading or for writing, in any order. The same one can be
 * there more than once. If add() fails, stops and returns its error. */

int ocre_vfs_messages_list(const char *directory, int (*add)(void *arg, const char *name), void *arg);

/* The next two are the parts of receive() that are the same everywhere. They are in messages.c and here.
 *
 * This one copies a message to the buffer of the container. If lost is not NULL, it adds the line with this number,
 * after the one with the topic if there is one. Returns the size, or -EMSGSIZE. */

ssize_t ocre_vfs_messages_copy(void *buffer, size_t size, const char *data, size_t data_size, bool has_topic,
			       const uint32_t *lost);

/* Adds two numbers of lost messages. The sum stays at the maximum, and does not start again from 0. */

static inline uint32_t ocre_vfs_messages_add(uint32_t a, uint32_t b)
{
	return a > UINT32_MAX - b ? UINT32_MAX : a + b;
}

#endif /* OCRE_VFS_MESSAGES_H */
