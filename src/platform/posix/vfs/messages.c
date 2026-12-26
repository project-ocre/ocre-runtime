/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sys/ioctl.h>

#include <ocre/platform/config.h>

#include "../../../vfs/drivers/messages.h"
#include "bus_directory.h"

/*
 * Each member has a pipe, as described in bus_directory.h, which is also the queue of a reader. Who sends a message
 * writes it to the pipes of all the readers of the topic. There is nobody in the middle.
 *
 * All that is written to a pipe has the same size, which is small enough for the kernel to never mix or split it. So
 * several processes can write to the same pipe, and also read from it. This is what who sends does if the queue is
 * full: it removes the oldest message by itself. So it does not matter if the reader is slow, or even stopped.
 *
 * The reader has to know how many messages it lost. So who removes one adds it to the number in the record that it
 * writes instead, together with the number that was in the removed one. Before the container gets a message, the reader
 * takes everything out of the pipe, so it knows all the numbers. Then it applies the limit of the queue by itself.
 *
 * A number is only forgotten if who sends removed a message, but cannot write its own one: if its process is killed at
 * this moment, or if it gives up after MAX_TRIES. In the second case, its write fails.
 */

/* What is sent to a member: the topic in the first line, if it reads all of them, and the message */

#define LINE_MAX_SIZE (OCRE_VFS_BUS_NAME_MAX + 1)
#define TOTAL_MAX     (LINE_MAX_SIZE + CONFIG_OCRE_VFS_MESSAGES_SIZE)

struct record {
	uint32_t lost; /* Messages that were removed from this pipe, and are not in the number of another record */
	uint16_t size;
	char data[TOTAL_MAX];
};

/* The preprocessor does not know sizeof. This is never less, because of what the compiler can add at the end. */

#define RECORD_MAX (4 + 2 + TOTAL_MAX + 3)

/* This is PIPE_BUF on Linux */

#if RECORD_MAX > 4096
#error "CONFIG_OCRE_VFS_MESSAGES_SIZE is too large"
#endif

/* The capacity of a pipe, in pages. By default it is 16, but the kernel has a limit for all the pipes of a user. After
 * it, they only get 2. So do not take more than needed, to be able to have more files open.
 */

#define READER_PAGES 8
#define WRITER_PAGES 1

/* There is only a whole number of messages in each page, and the first one can be used only in part */

#if CONFIG_OCRE_VFS_MESSAGES_QUEUE > (READER_PAGES - 1) * (4096 / RECORD_MAX)
#error "CONFIG_OCRE_VFS_MESSAGES_QUEUE is too large"
#endif

/* The roles in the directory of the bus */

#define READER	   'r'
#define WRITER	   'w' /* It only shows that somebody has the topic open */
#define READER_ALL 'a' /* It has no topic */

/* Who sends only gives up after this. Each time, somebody else used the room that it made, so this never happens if
 * they are not a lot more. It also has to be enough to make room in a pipe with large pages. */

#define MAX_TRIES  1000

/* One more than the limit, to know if there is another message before the oldest one is removed */

#define SLOTS	   (CONFIG_OCRE_VFS_MESSAGES_QUEUE + 1)

struct ocre_vfs_member {
	struct ocre_vfs_file *file;
	int fd;
	char *path;
	bool all;
	bool tell_lost;
	uint32_t lost; /* Since the last message that was received */

	/* The next message. It is only here if the container already tried to read it, but it did not fit. */

	bool has_next;
	struct record next;

	/* What was already taken out of the pipe */

	unsigned int first;
	unsigned int count;
	struct record queue[]; /* Only for a reader */
};

int ocre_vfs_messages_join(const char *directory, const char *topic, bool tell_lost, struct ocre_vfs_file *file,
			   struct ocre_vfs_member **member)
{
	const char role = !topic ? READER_ALL : file->flags & OCRE_VFS_READ ? READER : WRITER;
	const size_t slots = role == WRITER ? 0 : SLOTS;
	struct ocre_vfs_member *new_member = calloc(1, sizeof(*new_member) + slots * sizeof(struct record));

	if (!new_member) {
		return -ENOMEM;
	}

	new_member->file = file;
	new_member->all = !topic;
	new_member->tell_lost = tell_lost;
	new_member->fd = ocre_vfs_bus_join(directory, topic ? topic : "", role, &new_member->path);
	if (new_member->fd < 0) {
		int rc = new_member->fd;

		free(new_member);
		return rc;
	}

	/* If this fails, only the queue has another size */

	fcntl(new_member->fd, F_SETPIPE_SZ, (role == WRITER ? WRITER_PAGES : READER_PAGES) * sysconf(_SC_PAGESIZE));

	*member = new_member;

	return 0;
}

void ocre_vfs_messages_leave(struct ocre_vfs_member *member)
{
	ocre_vfs_unwatch(member->file);
	ocre_vfs_bus_leave(member->fd, member->path);
	free(member);
}

struct sending {
	const char *topic;
	int error;
	struct record message;
	struct record with_topic; /* For the readers of all the topics. Its size is 0 until it is needed. */
	struct record removed;
};

static bool is_receiver(void *arg, const char *name, char role)
{
	const struct sending *sending = arg;

	return role == READER_ALL || (role == READER && !strcmp(name, sending->topic));
}

/* Returns how many messages the reader loses with it, or 0 if there was nothing to remove */

static uint32_t remove_oldest(struct sending *sending, int fd)
{
	if (read(fd, &sending->removed, sizeof(sending->removed)) != (ssize_t)sizeof(sending->removed)) {
		return 0;
	}

	return ocre_vfs_messages_add(sending->removed.lost, 1);
}

static int deliver(void *arg, const char *name, char role, const char *id, int fd)
{
	struct sending *sending = arg;
	struct record *record = &sending->message;
	uint32_t lost = 0;
	int used = 0;

	if (role == READER_ALL) {
		record = &sending->with_topic;

		if (!record->size) {
			const size_t len = strlen(sending->topic);

			memcpy(record->data, sending->topic, len);
			record->data[len] = '\n';
			memcpy(record->data + len + 1, sending->message.data, sending->message.size);
			record->size = len + 1 + sending->message.size;
		}
	}

	if (!ioctl(fd, FIONREAD, &used) && used >= CONFIG_OCRE_VFS_MESSAGES_QUEUE * (int)sizeof(*record)) {
		lost = remove_oldest(sending, fd);
	}

	/* If the user has too many pipes, the kernel makes them smaller. Others can also send at the same time. */

	for (int i = 0; i < MAX_TRIES; i++) {
		record->lost = lost;

		if (write(fd, record, sizeof(*record)) >= 0) {
			return 0;
		}

		if (errno != EAGAIN) {
			break;
		}

		lost = ocre_vfs_messages_add(lost, remove_oldest(sending, fd));
	}

	/* Continue with the other readers, but do not say that everybody got it */

	sending->error = errno == EAGAIN ? -EBUSY : -errno;

	return 0;
}

int ocre_vfs_messages_send(const char *directory, const char *topic, const void *data, size_t size)
{
	/* Zero, because all of it is written */

	struct sending *sending = calloc(1, sizeof(*sending));

	if (!sending) {
		return -ENOMEM;
	}

	sending->topic = topic;
	sending->message.size = size;
	memcpy(sending->message.data, data, size);

	int rc = ocre_vfs_bus_for_each(directory, deliver, is_receiver, sending);

	rc = rc ? rc : sending->error;

	free(sending);

	return rc;
}

/* Takes out what is in the pipe now. Not more, because others could send faster than this. */

static int empty_pipe(struct ocre_vfs_member *member)
{
	int used = 0;

	if (ioctl(member->fd, FIONREAD, &used)) {
		return -errno;
	}

	for (; used > 0; used -= (int)sizeof(struct record)) {
		struct record *record = &member->queue[(member->first + member->count) % SLOTS];
		const ssize_t n = read(member->fd, record, sizeof(*record));

		if (n < 0) {
			/* Who sends can also remove something */

			return errno == EAGAIN ? 0 : -errno;
		}

		if (n != sizeof(*record) || record->size > sizeof(record->data)) {
			return -EIO;
		}

		member->lost = ocre_vfs_messages_add(member->lost, record->lost);
		member->count++;

		if (member->count > CONFIG_OCRE_VFS_MESSAGES_QUEUE) {
			member->first = (member->first + 1) % SLOTS;
			member->count--;
			member->lost = ocre_vfs_messages_add(member->lost, 1);
		}
	}

	return 0;
}

ssize_t ocre_vfs_messages_receive(struct ocre_vfs_member *member, void *buffer, size_t size)
{
	int rc = empty_pipe(member);

	if (rc) {
		return rc;
	}

	if (!member->has_next) {
		if (!member->count) {
			return -EAGAIN;
		}

		member->next = member->queue[member->first];
		member->first = (member->first + 1) % SLOTS;
		member->count--;
		member->has_next = true;
	}

	const ssize_t copied = ocre_vfs_messages_copy(buffer, size, member->next.data, member->next.size, member->all,
						      member->tell_lost ? &member->lost : NULL);

	if (copied >= 0) {
		member->has_next = false;
		member->lost = 0;
	}

	return copied;
}

bool ocre_vfs_messages_poll(struct ocre_vfs_member *member, int64_t *timeout)
{
	struct pollfd pfd = {.fd = member->fd, .events = POLLIN};

	if (member->has_next || member->count || poll(&pfd, 1, 0) > 0) {
		return true;
	}

	ocre_vfs_watch(member->file, member->fd, OCRE_VFS_READ, timeout);

	return false;
}

struct listing {
	int (*add)(void *arg, const char *name);
	void *arg;
};

static bool has_topic(void *arg, const char *name, char role)
{
	return role == READER || role == WRITER;
}

static int add_topic(void *arg, const char *name, char role, const char *id, int fd)
{
	const struct listing *listing = arg;

	return listing->add(listing->arg, name);
}

int ocre_vfs_messages_list(const char *directory, int (*add)(void *arg, const char *name), void *arg)
{
	struct listing listing = {.add = add, .arg = arg};

	return ocre_vfs_bus_for_each(directory, add_topic, has_topic, &listing);
}
