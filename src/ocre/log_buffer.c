/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <pthread.h>
#include <stdbool.h>

#include <ocre/platform/memory.h>

#include "log_buffer.h"

/* The buffer has a sequence of records: the number of the stream, the length of the data, and the data. The first two
 * have one byte each.
 */
#define HEADER_SIZE 2
#define RECORD_MAX  UINT8_MAX

struct ocre_log_buffer {
	/* These only grow. The place in the buffer is the remainder. */
	uint64_t start; /* Oldest record */
	uint64_t last;	/* Newest record, if there is any */
	uint64_t end;
	size_t size;
	uint8_t data[];
};

/* It is only held to copy a few bytes, so a single one for all the containers is enough. On Zephyr, the number of
 * mutexes is limited.
 */
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;

void ocre_log_buffer_forget(void)
{
	pthread_mutex_init(&mutex, NULL);
}

static uint8_t *at(struct ocre_log_buffer *log, uint64_t position)
{
	return &log->data[position % log->size];
}

static size_t record_len(struct ocre_log_buffer *log, uint64_t record)
{
	return *at(log, record + 1);
}

/* Remove the oldest records until there is room */
static void make_room(struct ocre_log_buffer *log, size_t len)
{
	while (log->end - log->start + len > log->size) {
		log->start += HEADER_SIZE + record_len(log, log->start);
	}
}

struct ocre_log_buffer *ocre_log_buffer_create(size_t size)
{
	/* There has to be room for the longest record */

	if (size < HEADER_SIZE + RECORD_MAX) {
		size = HEADER_SIZE + RECORD_MAX;
	}

	/* In the external RAM, if there is any: with many containers, this is a large part of the internal one */

	struct ocre_log_buffer *log = ocre_platform_malloc(sizeof(struct ocre_log_buffer) + size);
	if (log) {
		*log = (struct ocre_log_buffer){.size = size};
	}

	return log;
}

void ocre_log_buffer_destroy(struct ocre_log_buffer *log)
{
	ocre_platform_free(log);
}

void ocre_log_buffer_reset(struct ocre_log_buffer *log)
{
	pthread_mutex_lock(&mutex);
	log->start = log->end;
	pthread_mutex_unlock(&mutex);
}

void ocre_log_buffer_write(struct ocre_log_buffer *log, int stream, const void *data, size_t len)
{
	const uint8_t *bytes = data;

	pthread_mutex_lock(&mutex);

	for (size_t i = 0; i < len; i++) {
		/* Continue the last record if possible, because many programs write only a few bytes each time */

		make_room(log, 1);

		if (log->start == log->end || *at(log, log->last) != stream ||
		    record_len(log, log->last) == RECORD_MAX) {
			make_room(log, HEADER_SIZE + 1);
			log->last = log->end;
			*at(log, log->end++) = stream;
			*at(log, log->end++) = 0;
		}

		*at(log, log->end++) = bytes[i];
		(*at(log, log->last + 1))++;
	}

	pthread_mutex_unlock(&mutex);
}

struct ocre_log_position ocre_log_buffer_get_end(struct ocre_log_buffer *log)
{
	pthread_mutex_lock(&mutex);

	struct ocre_log_position position = {.record = log->end};

	/* The last record can still grow */

	if (log->start != log->end) {
		position = (struct ocre_log_position){.record = log->last, .done = record_len(log, log->last)};
	}

	pthread_mutex_unlock(&mutex);

	return position;
}

size_t ocre_log_buffer_read(struct ocre_log_buffer *log, struct ocre_log_position *position, int *stream, void *data,
			    size_t size)
{
	size_t len = 0;
	uint8_t *bytes = data;

	pthread_mutex_lock(&mutex);

	if (position->record < log->start) {
		*position = (struct ocre_log_position){.record = log->start};
	}

	/* The last record can still grow, so only leave it if there is another one */

	if (position->record < log->end && position->done == record_len(log, position->record) &&
	    position->record != log->last) {
		position->record += HEADER_SIZE + position->done;
		position->done = 0;
	}

	if (position->record < log->end) {
		*stream = *at(log, position->record);

		while (len < size && position->done < record_len(log, position->record)) {
			bytes[len++] = *at(log, position->record + HEADER_SIZE + position->done++);
		}
	}

	pthread_mutex_unlock(&mutex);

	return len;
}
