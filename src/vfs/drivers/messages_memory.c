/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/platform/config.h>

#include "../drivers.h"
#include "messages.h"

/*
 * For the systems where all the containers are in the same process. So a list has all the members. A message is only
 * once in memory, for all its readers. So all the messages of a topic together never need more memory than the queue of
 * one reader, and one message more for each reader that had no room for its next one.
 */

struct message {
	unsigned int refs;
	size_t size;
	char data[];
};

struct ocre_vfs_member {
	struct ocre_vfs_member *next_member;
	const char *directory;
	char *topic; /* NULL for all of them */
	struct ocre_vfs_file *file;
	bool reads;
	bool tell_lost;
	uint32_t lost; /* Since the last message that was received */

	/* The next message. It is only here if the container already tried to read it, but it did not fit. */

	struct message *next;

	unsigned int first;
	unsigned int count;
	struct message *queue[]; /* Only if it reads */
};

/* Protects everything here, also the messages. While it is held, it is allowed to call ocre_vfs_notify(). */

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct ocre_vfs_member *members;
static unsigned int program;

static void put_message_locked(struct message *message)
{
	if (message && !--message->refs) {
		free(message);
	}
}

int ocre_vfs_messages_join(const char *directory, const char *topic, bool tell_lost, struct ocre_vfs_file *file,
			   struct ocre_vfs_member **member)
{
	const bool reads = file->flags & OCRE_VFS_READ;
	const size_t queue = reads ? CONFIG_OCRE_VFS_MESSAGES_QUEUE : 0;
	struct ocre_vfs_member *new_member = calloc(1, sizeof(*new_member) + queue * sizeof(new_member->queue[0]));

	if (!new_member) {
		return -ENOMEM;
	}

	new_member->directory = directory;
	new_member->file = file;
	new_member->reads = reads;
	new_member->tell_lost = tell_lost;

	if (topic) {
		new_member->topic = strdup(topic);
		if (!new_member->topic) {
			free(new_member);
			return -ENOMEM;
		}
	}

	pthread_mutex_lock(&lock);

	if (ocre_vfs_is_other_program(&program)) {
		members = NULL;
	}

	new_member->next_member = members;
	members = new_member;
	pthread_mutex_unlock(&lock);

	*member = new_member;

	return 0;
}

static struct message *take_locked(struct ocre_vfs_member *member)
{
	struct message *message = member->queue[member->first];

	member->first = (member->first + 1) % CONFIG_OCRE_VFS_MESSAGES_QUEUE;
	member->count--;

	return message;
}

void ocre_vfs_messages_leave(struct ocre_vfs_member *member)
{
	struct ocre_vfs_member **position = &members;

	pthread_mutex_lock(&lock);

	while (*position != member) {
		position = &(*position)->next_member;
	}

	*position = member->next_member;
	put_message_locked(member->next);

	while (member->count) {
		put_message_locked(take_locked(member));
	}

	pthread_mutex_unlock(&lock);

	free(member->topic);
	free(member);
}

/* The first line is only there if topic is not NULL */

static struct message *new_message(const char *topic, const void *data, size_t size)
{
	const size_t line = topic ? strlen(topic) + 1 : 0;
	struct message *message = malloc(sizeof(*message) + line + size);

	if (!message) {
		return NULL;
	}

	message->refs = 1;
	message->size = line + size;

	if (line) {
		memcpy(message->data, topic, line - 1);
		message->data[line - 1] = '\n';
	}

	memcpy(message->data + line, data, size);

	return message;
}

static void deliver_locked(struct ocre_vfs_member *member, struct message *message)
{
	if (member->count == CONFIG_OCRE_VFS_MESSAGES_QUEUE) {
		put_message_locked(take_locked(member));
		member->lost = ocre_vfs_messages_add(member->lost, 1);
	}

	message->refs++;
	member->queue[(member->first + member->count++) % CONFIG_OCRE_VFS_MESSAGES_QUEUE] = message;
	ocre_vfs_notify(member->file);
}

int ocre_vfs_messages_send(const char *directory, const char *topic, const void *data, size_t size)
{
	int rc = 0;

	/* Only created if there is somebody to read them */

	struct message *message = NULL;
	struct message *with_topic = NULL;

	pthread_mutex_lock(&lock);

	for (struct ocre_vfs_member *member = members; member; member = member->next_member) {
		if (!member->reads || strcmp(member->directory, directory) ||
		    (member->topic && strcmp(member->topic, topic))) {
			continue;
		}

		struct message **needed = member->topic ? &message : &with_topic;

		if (!*needed) {
			*needed = new_message(member->topic ? NULL : topic, data, size);
		}

		if (*needed) {
			deliver_locked(member, *needed);
		} else {
			rc = -ENOMEM;
		}
	}

	put_message_locked(message);
	put_message_locked(with_topic);

	pthread_mutex_unlock(&lock);

	return rc;
}

ssize_t ocre_vfs_messages_receive(struct ocre_vfs_member *member, void *buffer, size_t size)
{
	ssize_t rc = -EAGAIN;

	pthread_mutex_lock(&lock);

	if (!member->next && member->count) {
		member->next = take_locked(member);
	}

	if (member->next) {
		rc = ocre_vfs_messages_copy(buffer, size, member->next->data, member->next->size, !member->topic,
					    member->tell_lost ? &member->lost : NULL);
	}

	if (rc >= 0) {
		put_message_locked(member->next);
		member->next = NULL;
		member->lost = 0;
	}

	pthread_mutex_unlock(&lock);

	return rc;
}

bool ocre_vfs_messages_poll(struct ocre_vfs_member *member, int64_t *timeout)
{
	pthread_mutex_lock(&lock);
	bool ready = member->next || member->count;
	pthread_mutex_unlock(&lock);

	/* Who sends calls ocre_vfs_notify(), so there is no timeout */

	return ready;
}

int ocre_vfs_messages_list(const char *directory, int (*add)(void *arg, const char *name), void *arg)
{
	int rc = 0;

	pthread_mutex_lock(&lock);

	for (const struct ocre_vfs_member *member = members; member; member = member->next_member) {
		if (member->topic && !strcmp(member->directory, directory)) {
			rc = add(arg, member->topic);
			if (rc) {
				break;
			}
		}
	}

	pthread_mutex_unlock(&lock);

	return rc;
}
