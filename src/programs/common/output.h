/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OUTPUT_H
#define OCRE_OUTPUT_H

#include <poll.h>
#include <stdbool.h>

/**
 * @file
 * @brief Output of a container
 *
 * The supervisor gives a pipe to the container for each of its output streams. It copies everything to the log and, if
 * there is one, to the actual file, like the terminal of the user. There is another pipe for the messages of the
 * supervisor and of the process of the container, which only go to the log.
 *
 * It is a pseudo-terminal instead of a pipe if the actual file is a terminal, or if there is only the log. Then the
 * programs write each line immediately, instead of when they have a large block or exit.
 *
 * The log is in the files "log" and, when this one is full, "log.old". So it keeps the end of the output, up to
 * CONFIG_OCRE_CONTAINER_LOG_SIZE. It has a sequence of records: the number of the stream (1 or 2) and the length of the
 * data, both as 32-bit integers in the byte order of the host, and then the data. With the number 3, there is no data:
 * the container has ended, and does not start again by itself.
 */

/* Values for the targets, besides a file descriptor */
#define OCRE_OUTPUT_LOG_ONLY (-1) /**< The stream only goes to the log */
#define OCRE_OUTPUT_IGNORED  (-2) /**< The stream does not use a pipe at all */

/** How many clients can be attached at the same time */
#define OCRE_OUTPUT_CLIENTS  16

/** How many file descriptors to wait for: the outputs, the messages, the input, and the input of each client */
#define OCRE_OUTPUT_PFDS     (4 + OCRE_OUTPUT_CLIENTS)

/** The output of one container */
struct ocre_output;

/**
 * @brief Open the log of a container, and the pipe for the messages
 *
 * @param dir Directory of the log. It must be valid until ocre_output_close().
 *
 * @return The output, or NULL on failure
 */
struct ocre_output *ocre_output_open(const char *dir);

/**
 * @brief Get where to write the messages to. It is valid until ocre_output_close().
 */
int ocre_output_get_messages_fd(const struct ocre_output *output);

/**
 * @brief Begin a new log
 *
 * This does not disturb who is reading the previous one.
 */
void ocre_output_reset(struct ocre_output *output);

/**
 * @brief Prepare the output streams before the container starts
 *
 * @param targets Where to copy stdout and stderr to, besides the log. The file descriptors are duplicated. Each one can
 * also be OCRE_OUTPUT_LOG_ONLY or OCRE_OUTPUT_IGNORED.
 * @param[out] ends Where the container should write its stdout and stderr to. The caller should close them. -1 if
 * ignored.
 *
 * @return 0 on success
 */
int ocre_output_start(struct ocre_output *output, const int targets[2], int ends[2]);

/**
 * @brief Create an input for the container, which gets what the attached clients write
 *
 * It is a pseudo-terminal, so it is possible to edit a line before it is sent. The attached clients also see what is
 * typed, but it is not in the log. It exists until all the copies of its end are closed.
 *
 * @return The end for the container, to be closed by the caller. -1 on failure.
 */
int ocre_output_start_input(struct ocre_output *output);

/**
 * @brief Create a pseudo-terminal
 *
 * @param[out] ends The first one is for the side with the screen and the keys, and the second one for the program.
 * Reading from the first one fails after all the copies of the second one are closed.
 * @param raw Do not change anything on the way, because the actual terminal does it
 *
 * @return 0 on success
 */
int ocre_output_open_terminal(int ends[2], bool raw);

/**
 * @brief Attach a client
 *
 * From now on, it gets a copy of the output, but the container never waits for it. It is detached when it closes its
 * ends, or in ocre_output_close().
 *
 * @param fds Where to read its input from, and where to write stdout and stderr to. These have to be pipes or sockets,
 * and are duplicated.
 *
 * @return 0 on success
 */
int ocre_output_attach(struct ocre_output *output, const int fds[3]);

/**
 * @brief Do not wait for the targets anymore
 *
 * What they are not ready to receive only goes to the log.
 */
void ocre_output_do_not_wait(struct ocre_output *output);

/**
 * @brief Close the targets
 *
 * From now on, the output only goes to the log and to the attached clients.
 */
void ocre_output_close_targets(struct ocre_output *output);

/**
 * @brief Check if there can be more output of the container
 *
 * This is false after all the copies of the ends are closed, and everything is copied.
 */
bool ocre_output_is_active(const struct ocre_output *output);

/**
 * @brief Get what to wait for before ocre_output_process()
 */
void ocre_output_get_pfds(const struct ocre_output *output, struct pollfd pfds[OCRE_OUTPUT_PFDS]);

/**
 * @brief Copy what is available
 *
 * This only blocks for some milliseconds, also if nobody reads the targets. It uses the timer of the process for this,
 * so the process needs a handler for SIGALRM, without SA_RESTART, and must not block this signal.
 */
void ocre_output_process(struct ocre_output *output);

/**
 * @brief Write to the log that there is nothing more
 *
 * After this, who follows the log ends, also if the supervisor is still there.
 */
void ocre_output_end(struct ocre_output *output);

/**
 * @brief Wait for the processes that follow the log, before its files are removed
 *
 * Call ocre_output_end() before this. It only waits for some seconds, because a terminal could never take the rest.
 */
void ocre_output_wait_for_readers(const struct ocre_output *output);

/**
 * @brief Detach the clients, close everything, and free the structure
 *
 * What was not copied yet is lost, so call ocre_output_process() before.
 */
void ocre_output_close(struct ocre_output *output);

/**
 * @brief Write the log of a container to other files
 *
 * Any number of processes can do it at the same time.
 *
 * @param dir Directory of the log
 * @param follow Also write the new output, until the container has no supervisor. Otherwise, this only writes what is
 * there when it begins.
 * @param stdout_fd Where to write what came from stdout
 * @param stderr_fd Where to write what came from stderr
 *
 * @return Zero on success, also if there is no log, or if nobody reads it anymore. With follow, it fails if the
 * container was removed before everything was read.
 */
int ocre_output_print(const char *dir, bool follow, int stdout_fd, int stderr_fd);

#endif /* OCRE_OUTPUT_H */
