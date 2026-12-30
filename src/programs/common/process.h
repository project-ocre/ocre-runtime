/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PROCESS_H
#define OCRE_PROCESS_H

#include <errno.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#include <ocre/error.h>
#include <ocre/ipc/protocol.h>

#include "../../ocre/container.h"
#include "../../ocre/container_config.h"

/**
 * @file
 * @brief The process of a container
 *
 * It loads the container, runs it with the runtime engine, and ends. Everything else is done by its supervisor.
 */

/** What the process needs. It gets a copy of everything with the fork. */
struct process_params {
	const char *workdir; /**< Absolute path of the working directory */
	const char *id;	     /**< The ID of the container */
	const struct ocre_container_config *config;
	bool is_new; /**< It was not saved yet. Check ocre_context_load_container(). */

	/** For the container. None of them can be one of the standard streams. */
	int stdio[OCRE_IPC_STDIO_COUNT];

	int messages; /**< For our own messages */

	/** Until the container starts, our messages go to the standard error instead, which is for the user */
	bool started_by_user;
};

/** What the process sends to the pipe */
struct process_message {
	/** What has happened */
	enum {
		PROCESS_STARTED, /**< The container runs */
		PROCESS_EXITED,	 /**< The container has ended, and the process ends too */
		PROCESS_FAILED, /**< It did not start. The text of the error is everything until the end of the pipe. */
		PROCESS_ADDED,	/**< The container is fine. What its image adds is everything until the end of the pipe.
				 */
	} type;
	int exit_status;	   /**< Only for PROCESS_EXITED */
	enum ocre_error_code code; /**< Only for PROCESS_FAILED */
};

/** The text of an error, as far as it was received */
struct process_text {
	char *text;  /**< It ends with a zero byte. NULL if there is nothing yet. To be freed. */
	size_t len;  /**< Without the zero byte */
	bool failed; /**< There was no memory for all of it */
};

/**
 * @brief Add what there is in the pipe to the text
 *
 * @return As read(): 0 at the end, or negative if there is nothing now. Without memory for it, this is also the end,
 * and failed is set.
 */
static inline ssize_t ocre_process_read_text(int fd, struct process_text *text)
{
	const size_t max = 512;

	char *larger = realloc(text->text, text->len + max + 1);
	if (!larger) {
		text->failed = true;
		return 0;
	}

	const ssize_t len = read(fd, larger + text->len, max);

	text->text = larger;
	text->len += len > 0 ? len : 0;
	larger[text->len] = '\0';

	return len;
}

/** @brief Set the error to a text that was received, which can have several lines */
static inline void ocre_process_set_error(struct ocre_error *error, enum ocre_error_code code,
					  const struct process_text *text)
{
	const char *line = text->len ? text->text : "Not enough memory";
	size_t len = strcspn(line, "\n");

	ocre_error_set(error, code, "%.*s", (int)len, line);

	while (line[len]) {
		line += len + 1;
		len = strcspn(line, "\n");
		ocre_error_add_line(error, "%.*s", (int)len, line);
	}
}

/**
 * @brief Fork a process that does not depend on who starts it
 *
 * It has its own session, and only the standard streams and these file descriptors.
 *
 * @param keep File descriptors to keep. Can be NULL if there are none.
 * @param count How many there are
 *
 * @return Same as fork()
 */
pid_t ocre_process_fork(const int *keep, int count);

/**
 * @brief End a process that was forked by one of these functions
 *
 * This is exit() without the destructors of the libraries. If the program had other threads during the fork, one of
 * them can have had a lock of a library, which is never released here. A destructor would wait for it forever.
 */
_Noreturn void ocre_process_end(int status);

/**
 * @brief Start the process of a container
 *
 * It is killed if the calling process ends.
 *
 * @param[out] messages Pipe with a struct process_message for each thing that happens. If the process ends before,
 * there is none.
 *
 * @return The PID of the process, or negative on failure. In this case errno is set.
 */
pid_t ocre_process_start(const struct process_params *params, int *messages);

/**
 * @brief Check if a new container can be loaded, in another process, because an invalid image could crash it
 *
 * This also creates its root filesystem.
 *
 * @param[out] additions What its image adds. It must be empty before, and should be cleared with
 * ocre_container_additions_clear(), even on failure.
 * @param error Why it cannot. It must be empty before.
 *
 * @return 0 if it can
 */
int ocre_process_check(const char *workdir, const char *id, const struct ocre_container_config *config,
		       struct ocre_container_additions *additions, struct ocre_error *error);

#endif /* OCRE_PROCESS_H */
