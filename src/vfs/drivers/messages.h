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

/**
 * @file
 * @brief How the messages get from one container to the others
 *
 * There are two ways: on Linux the containers are in different processes, so it is in src/platform/posix/vfs. On Zephyr
 * and NuttX everything is in the memory of one process.
 *
 * Each open file is a member of a topic. If it was opened for reading, it has a queue with room for
 * CONFIG_OCRE_VFS_MESSAGES_QUEUE messages. When it is full, the oldest one is lost.
 *
 * The functions return a negative errno value on failure.
 */

/** An open file */
struct ocre_vfs_member;

/**
 * @brief Add a member, for open()
 *
 * It is a reader if the file is open for reading. Otherwise it only shows that somebody has the topic open.
 *
 * @param directory The one of the bus. It has to stay valid until the member leaves.
 * @param topic The name of the topic. If it is NULL, the member gets the messages of all the topics, with their name in
 * the first line.
 * @param tell_lost If it is true, the next line is how many messages this member lost since it received the last one
 * @param file The file, for ocre_vfs_notify()
 * @param[out] member The member, for ocre_vfs_messages_leave()
 */
int ocre_vfs_messages_join(const char *directory, const char *topic, bool tell_lost, struct ocre_vfs_file *file,
			   struct ocre_vfs_member **member);

/**
 * @brief Remove a member, for close(), with the messages that it did not receive
 *
 * After this, nobody uses its file anymore.
 */
void ocre_vfs_messages_leave(struct ocre_vfs_member *member);

/**
 * @brief Give a message to all the members that read this topic, without waiting for them
 *
 * Without any, this is a success. If it fails for some of them, the others still get it.
 *
 * @param directory The one of the bus
 * @param topic The name of the topic
 * @param data The message
 * @param size At most CONFIG_OCRE_VFS_MESSAGES_SIZE. The caller has to check it.
 */
int ocre_vfs_messages_send(const char *directory, const char *topic, const void *data, size_t size);

/**
 * @brief Get the next message
 *
 * @return The size of what is in the buffer, or -EAGAIN if there is no message. If it does not fit, this fails with
 * -EMSGSIZE and keeps it.
 */
ssize_t ocre_vfs_messages_receive(struct ocre_vfs_member *member, void *buffer, size_t size);

/**
 * @brief Tell if there is something to receive. If not, ocre_vfs_notify() is called when there is.
 *
 * @param timeout The one of poll()
 */
bool ocre_vfs_messages_poll(struct ocre_vfs_member *member, int64_t *timeout);

/**
 * @brief Call a function with each topic that somebody has open, for reading or for writing, in any order
 *
 * The same one can be there more than once.
 *
 * @param directory The one of the bus
 * @param add The function. If it fails, this stops and returns its error. It must not call the functions of this file.
 * @param arg For the function
 */
int ocre_vfs_messages_list(const char *directory, int (*add)(void *arg, const char *name), void *arg);

/**
 * @brief Copy a message to the buffer of the container
 *
 * This and ocre_vfs_messages_add() are the parts of ocre_vfs_messages_receive() that are the same everywhere. They are
 * in messages.c and here.
 *
 * @param buffer The buffer of the container
 * @param size Its size
 * @param data The message, with the line of its topic if has_topic is true
 * @param data_size Its size
 * @param has_topic If the first line is the topic
 * @param lost If it is not NULL, this adds the line with this number, after the one with the topic if there is one
 *
 * @return The size, or -EMSGSIZE if it does not fit
 */
ssize_t ocre_vfs_messages_copy(void *buffer, size_t size, const char *data, size_t data_size, bool has_topic,
			       const uint32_t *lost);

/** Add two numbers of lost messages. The sum stays at the maximum, and does not start again from 0. */
static inline uint32_t ocre_vfs_messages_add(uint32_t a, uint32_t b)
{
	return a > UINT32_MAX - b ? UINT32_MAX : a + b;
}

#endif /* OCRE_VFS_MESSAGES_H */
