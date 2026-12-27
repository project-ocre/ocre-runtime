/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_DAEMON_H
#define OCRE_TEST_DAEMON_H

#include <stdbool.h>
#include <sys/types.h>

/* These must be run from the build directory of Ocre */
#define OCRED_PATH    "./src/programs/daemon/ocred/ocred"
#define OCRE_CLI_PATH "./src/programs/daemon/ocre"

/* The daemon started by setUp() for each test. Check setup.c. */
extern pid_t daemon_pid;
extern char daemon_socket[];
extern char daemon_pid_file[];

/* If set, the next daemons use this log file. It is reset by setUp(). */
extern const char *daemon_log_file;

/* If set, the next daemons print the requests and their answers. The same for setUp(). */
extern bool daemon_verbose;

/**
 * @brief Start a daemon, without waiting for it to be ready
 */
pid_t daemon_spawn(const char *socket_path, const char *pid_file);

/**
 * @brief Start the daemon used by the tests, and wait for it to be ready. Aborts on failure.
 */
void daemon_start(void);

/**
 * @brief Wait for a process to exit
 *
 * @return The exit status, or negative if it was killed by a signal or if it did not exit in time
 */
int daemon_wait(pid_t pid);

#endif /* OCRE_TEST_DAEMON_H */
