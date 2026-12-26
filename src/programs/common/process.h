/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PROCESS_H
#define OCRE_PROCESS_H

#include <stdbool.h>
#include <sys/types.h>

#include <ocre/ipc/protocol.h>

#include "../../ocre/container_config.h"

/*
 * The process of a container
 *
 * It loads the container, runs it with the runtime engine, and ends. Everything else is done by its supervisor.
 */

struct process_params {
	const char *workdir; /**< Absolute path of the working directory */
	const char *id;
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
	enum {
		PROCESS_STARTED,
		PROCESS_EXITED,
	} type;
	int exit_status; /**< Only for PROCESS_EXITED */
};

/**
 * @brief Fork a process that does not depend on who starts it
 *
 * It has its own session, and only the standard streams and these file descriptors.
 *
 * @param keep File descriptors to keep. Can be NULL if there are none.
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
 * @return The PID of the process, or negative on failure
 */
pid_t ocre_process_start(const struct process_params *params, int *messages);

/**
 * @brief Check if a new container can be loaded, in another process, because an invalid image could crash it
 *
 * This also creates its root filesystem.
 *
 * @return 0 if it can
 */
int ocre_process_check(const char *workdir, const char *id, const struct ocre_container_config *config);

#endif /* OCRE_PROCESS_H */
