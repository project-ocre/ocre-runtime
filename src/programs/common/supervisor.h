/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_SUPERVISOR_H
#define OCRE_SUPERVISOR_H

#include "restart.h"

/*
 * The supervisor of a container
 *
 * This is a process that starts the container again after it exits. There is only one for the containers that have a
 * restart policy. It does not have the runtime engine, so it is small, and it cannot crash together with the container.
 *
 * It does not need to be the parent of the process of the container: it waits for the lock of the container, which is
 * free when this process ends, for whatever reason. While it waits to start the container again, the lock is free, so
 * all the commands can be used.
 *
 * The restart file in the directory of the container has the name of the supervisor that is in charge. The others
 * give up. If there is no such file, the user has stopped the container.
 */

/** Longest name of a supervisor, with the zero at the end */
#define SUPERVISOR_NAME_SIZE 48

/**
 * @brief Choose the name of a new supervisor
 */
void ocre_supervisor_set_name(char name[SUPERVISOR_NAME_SIZE]);

/**
 * @brief A supervisor does not want to start the container anymore. Nothing happens if it is not in charge.
 */
void ocre_supervisor_give_up(const char *containers_dir, const char *id, const char *name);

/**
 * @brief Start the supervisor of a container that has just started
 *
 * @param containers_dir Absolute path of the directory of the containers
 * @param id The ID of the container
 * @param name Name of the supervisor. It is already in the restart file.
 * @param restart The policy
 * @param start Function that starts the container, if the supervisor is still in charge. It returns 0 on success, a
 * negative value if the container could not be started, and a positive one if the supervisor is not in charge anymore.
 * @param arg Argument for this function
 *
 * @return 0 on success, negative on failure
 */
int ocre_supervisor_start(const char *containers_dir, const char *id, const char *name, const struct restart *restart,
			  int (*start)(void *arg), void *arg);

#endif /* OCRE_SUPERVISOR_H */
