/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OUTPUT_H
#define OCRE_OUTPUT_H

#include <stdbool.h>

/*
 * Output of the containers on Linux
 *
 * Who runs the container gives it a pipe for each of its output streams. A thread copies everything to a log in the
 * directory of the container and, if there is one, to the actual file, like the terminal of the user.
 *
 * It is a pseudo-terminal instead of a pipe if the actual file is a terminal, or if there is only the log. Then the
 * programs write each line immediately, instead of when they have a large block or exit.
 *
 * The log is in the files "log" and, when this one is full, "log.old". So it keeps the end of the output, up to twice
 * the size of a file. It has a sequence of records: the number of the stream (1 or 2) and the length of the data, both
 * as 32-bit integers in the byte order of the host, and then the data.
 */

/** Maximum size of each of the files of the log */
#define OCRE_OUTPUT_FILE_MAX (512 * 1024)

/** Values for the targets, besides a file descriptor */
#define OCRE_OUTPUT_LOG_ONLY (-1)
#define OCRE_OUTPUT_IGNORED  (-2) /**< The stream does not use a pipe at all */

struct ocre_output;

/**
 * @brief Start to copy the output of a container
 *
 * The previous log is removed.
 *
 * @param dir Directory for the log
 * @param targets Where to copy stdout and stderr to, besides the log. The file descriptors are duplicated.
 * @param[out] pipes Where the container should write its stdout and stderr to. The caller should close them. -1 if
 * ignored.
 * @param event_fd An eventfd to be written when everything is copied, or -1
 *
 * @return NULL on failure
 */
struct ocre_output *ocre_output_start(const char *dir, const int targets[2], int pipes[2], int event_fd);

/**
 * @brief Do not wait for the targets anymore
 *
 * What they are not ready to receive only goes to the log.
 */
void ocre_output_do_not_wait(struct ocre_output *output);

/**
 * @brief Wait until everything is copied
 *
 * All the copies of the pipes must be closed before. Otherwise, this blocks.
 */
void ocre_output_wait(struct ocre_output *output);

/**
 * @brief Free the resources, after ocre_output_wait()
 */
void ocre_output_free(struct ocre_output *output);

/**
 * @brief Write the log of a container to other files
 *
 * @param dir Directory of the log
 * @param follow Also write the new output, until the container is not running
 * @param stdout_fd Where to write what came from stdout
 * @param stderr_fd Where to write what came from stderr
 * @param is_running Function that tells if the container is running. Only used to follow.
 * @param arg Argument for is_running
 *
 * @return Zero on success, also if there is no log
 */
int ocre_output_print(const char *dir, bool follow, int stdout_fd, int stderr_fd, bool (*is_running)(void *arg),
		      void *arg);

#endif /* OCRE_OUTPUT_H */
