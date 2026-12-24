/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRED_PID_FILE_H
#define OCRED_PID_FILE_H

/**
 * @brief Create, lock, and write the PID file
 *
 * The file is kept open and locked until ocred_pid_file_release() or until the process ends. So, this fails if there is
 * another process using it.
 *
 * @return 0 on success
 */
int ocred_pid_file_acquire(const char *path);

/**
 * @brief Remove the PID file and release the lock
 */
void ocred_pid_file_release(void);

#endif /* OCRED_PID_FILE_H */
