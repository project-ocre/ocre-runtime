/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_DAEMONLESS_PROCESS_H
#define OCRE_DAEMONLESS_PROCESS_H

#include <stdbool.h>

#include <ocre/ipc/protocol.h>

/*
 * The process of a container
 *
 * These functions are only for a process created just for this, by fork(), because they initialize the runtime engine
 * and change the logs and the signals of the whole process.
 */

/* File descriptors of the process, besides the standard ones. Nothing else is open when it starts. */
#define PROCESS_LOCK_FD		3 /**< The locked lock file of the container */
#define PROCESS_WORKDIR_LOCK_FD 4 /**< The shared lock of the working directory */
#define PROCESS_CONTROL_FD	5 /**< Control socket, already listening */
#define PROCESS_PARENT_FD	6 /**< Socket to tell the parent about the start. It hangs up when the parent exits. */
#define PROCESS_FD_COUNT	7

struct process_params {
	const char *id;
	const char *image_path;
	const char *container_dir;
	const char *volumes_dir;  /**< Directory of the named volumes */
	const char *control_path; /**< Path of the control socket */
	const struct ocre_ipc_request *config;
	bool keep_stdout; /**< Keep the standard output in the log */
	bool keep_stderr; /**< Keep the standard error in the log */
};

/**
 * @brief Check if there is a runtime engine with this name
 *
 * @param name NULL for the default one
 */
bool process_has_runtime(const char *name);

/**
 * @brief Let the runtime engine check the arguments, the image and the mounts of a container
 *
 * @return 0 if the container can be created
 */
int process_check(const struct process_params *params);

/**
 * @brief Run a container until it exits, and keep its state up to date in the working directory
 *
 * @return 0 if it was started, and the final state was saved
 */
int process_run(const struct process_params *params);

#endif /* OCRE_DAEMONLESS_PROCESS_H */
