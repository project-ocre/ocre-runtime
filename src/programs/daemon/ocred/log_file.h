/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRED_LOG_FILE_H
#define OCRED_LOG_FILE_H

#include <signal.h>

/**
 * @brief Open the file that receives the messages of the daemon
 *
 * They still go to the standard error until ocred_log_file_start(), so the user can see why the daemon does not start.
 *
 * SIGHUP opens the file again, because it could have been renamed by a program that rotates logs. The signal is blocked
 * in the current thread, and in the ones that it creates, so it never interrupts the containers.
 *
 * @param path The file. It must be valid for as long as the daemon runs.
 * @param wait_mask Set to the signals to be blocked while the main thread waits, which allow SIGHUP
 *
 * @return 0 on success, negative on failure
 */
int ocred_log_file_open(const char *path, sigset_t *wait_mask);

/**
 * @brief From now on, write the messages of the daemon to the file, if there is one
 */
void ocred_log_file_start(void);

#endif /* OCRED_LOG_FILE_H */
