/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_LIBRARY_H
#define OCRE_LIBRARY_H

#include <ocre/runtime/vtable.h>

struct ocre_context;
struct ocre_error;

/**
 * @brief Initialize the Ocre Library and register runtime engines
 *
 * This function initializes the Ocre Library, and registers the additional runtime engines that you give. It must be
 * called before any other function of the Ocre Library. It can be called again after ocre_deinitialize().
 *
 * In a client of the daemon, this does nothing, because the runtime engines are in the daemon.
 *
 * @param vtable A pointer to a NULL-terminated Array of runtime engine vtables to register. Can be NULL. Each vtable
 * must stay valid until ocre_deinitialize() returns. The array itself is only used during this call.
 *
 * @return 0 on success, non-zero on failure
 */
int ocre_initialize(const struct ocre_runtime_vtable *const vtable[]);

/**
 * @brief Creates a new Ocre Context
 *
 * Creates a new Ocre Context with the specified working directory.
 *
 * Creating multiple Ocre Contexts is allowed, but each context must have its own working directory. Using the same
 * working directory for multiple contexts will result in an error.
 *
 * With CONFIG_OCRE_KEEP_CONTAINERS, this loads the containers that were in the working directory the last time. If one
 * of them cannot be used, for example because this version does not have its runtime engine, its status is ERROR, and
 * it can only be removed. Check ocre_context_start_at_boot() to start them.
 *
 * In a client of the daemon, this connects to the daemon, and the working directory is the one of the daemon.
 *
 * @param workdir The working directory for the new context, or NULL for the default one. It can be relative to the
 * current directory. Then the paths that a runtime engine gets are relative too.
 * @param[out] error Why it failed, or NULL if you do not need it. OCRE_ERROR_IN_USE if somebody else uses the working
 * directory
 *
 * @return a pointer to the newly created Ocre Context on success, NULL on failure
 */
struct ocre_context *ocre_create_context(const char *workdir, struct ocre_error *error);

/**
 * @brief Destroys an Ocre Context
 *
 * Destroys an Ocre Context. If there are any running containers, they will be killed and removed. To let them finish
 * first, call ocre_context_stop_containers().
 *
 * With CONFIG_OCRE_KEEP_CONTAINERS, they are only killed, and the next context with the same working directory has them
 * again. Only the ones that were created with auto_remove are removed.
 *
 * If a container is still running 5 seconds after it was killed, this fails. Then the context can still be used. It has
 * the same containers, except for the ones with auto_remove that have ended, but none of the others runs anymore. Check
 * ocre_context_stop_containers().
 *
 * In a client of the daemon, this only closes the connection. The containers go on.
 *
 * @param context A pointer to the Ocre Context to destroy.
 *
 * @return 0 on success, non-zero on failure
 */
int ocre_destroy_context(struct ocre_context *context);

/**
 * @brief Deinitializes the Ocre Library
 *
 * Deinitializes the Ocre Library, destroying all contexts and containers.
 *
 * Any errors will be ignored. But a context that cannot be destroyed, because one of its containers does not end, stays
 * with its containers, and so do all the runtime engines. Call this again when the container has ended. Do not call
 * ocre_initialize() before that: it would forget the context. To know if this can happen, call ocre_destroy_context()
 * for each context first.
 */
void ocre_deinitialize(void);

#endif /* OCRE_LIBRARY_H */
