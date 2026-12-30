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

/**
 * @file
 * @brief Log of a container in memory
 *
 * It keeps the end of the output, and which stream each part comes from. Any number of threads can read it, also while
 * another one writes.
 */

/** The log of one container */
struct ocre_log_buffer;

/** Where a reader is. Set it to zero to begin with the oldest output. */
struct ocre_log_position {
	uint64_t record; /**< Which part of the output. It only grows. */
	size_t done;	 /**< How many bytes of this part were already read */
};

/**
 * @brief Create an empty log
 *
 * @param size How much memory to use for the output, in bytes. A part of it is for which stream the output comes from.
 *
 * @return The log, or NULL if there is no memory. It has to be freed with ocre_log_buffer_destroy().
 */
struct ocre_log_buffer *ocre_log_buffer_create(size_t size);

/**
 * @brief Forget all the logs, because the program that had them is gone
 *
 * On NuttX, the variables stay when a program ends. To be called before there is any log.
 */
void ocre_log_buffer_forget(void);

/**
 * @brief Free a log. Nobody can be reading it anymore.
 *
 * @param log The log. NULL does nothing.
 */
void ocre_log_buffer_destroy(struct ocre_log_buffer *log);

/**
 * @brief Forget everything. The readers continue with what is written after this.
 */
void ocre_log_buffer_reset(struct ocre_log_buffer *log);

/**
 * @brief Add output of the container
 *
 * It never fails, and does not wait for the readers. If there is no room, the oldest output is overwritten.
 *
 * @param stream Where it comes from: 1 for stdout, and 2 for stderr. It is stored in one byte.
 */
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
