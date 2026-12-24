/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_LOG_BUFFER_H
#define OCRE_LOG_BUFFER_H

#include <stddef.h>
#include <stdint.h>

/*
 * Log of a container in memory
 *
 * It keeps the end of the output, and which stream each part comes from. Any number of threads can read it, also while
 * another one writes.
 */

struct ocre_log_buffer;

/** Where a reader is. Set it to zero to begin with the oldest output. */
struct ocre_log_position {
	uint64_t record;
	size_t done;
};

/**
 * @param size How much memory to use for the output, in bytes. A part of it is for which stream the output comes from.
 */
struct ocre_log_buffer *ocre_log_buffer_create(size_t size);

void ocre_log_buffer_destroy(struct ocre_log_buffer *log);

/**
 * @brief Forget everything. The readers continue with what is written after this.
 */
void ocre_log_buffer_reset(struct ocre_log_buffer *log);

void ocre_log_buffer_write(struct ocre_log_buffer *log, int stream, const void *data, size_t len);

/**
 * @brief Get where to begin to read only what is written after this
 */
struct ocre_log_position ocre_log_buffer_get_end(struct ocre_log_buffer *log);

/**
 * @brief Read the next part of the output
 *
 * What was already overwritten is skipped.
 *
 * @param[in,out] position Where to read from. It is moved to after what was read.
 * @param[out] stream The stream that all the returned data comes from
 *
 * @return How many bytes were read. Zero if there is nothing new.
 */
size_t ocre_log_buffer_read(struct ocre_log_buffer *log, struct ocre_log_position *position, int *stream, void *data,
			    size_t size);

#endif /* OCRE_LOG_BUFFER_H */
