/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRED_LOG_FILE_H
#define OCRED_LOG_FILE_H

/**
 * @brief Open the file that receives the messages of the daemon
 *
 * They still go to the standard error until ocred_log_file_start(), so the user can see why the daemon does not start.
 *
 * SIGHUP opens the file again, because it could have been renamed by a program that rotates logs. The signal is blocked
 * in the current thread, and in the ones that it creates, so it never interrupts the containers. The caller allows it
 * while it waits.
 *
 * @param path The file. It must be valid for as long as the daemon runs.
 *
 * @return 0 on success, negative on failure
 */
int ocred_log_file_open(const char *path);

/**
 * @brief From now on, write the messages of the daemon to the file, if there is one
 */
void ocred_log_file_start(void);

#endif /* OCRED_LOG_FILE_H */
