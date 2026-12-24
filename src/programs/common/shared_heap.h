/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_SHARED_HEAP_H
#define OCRE_SHARED_HEAP_H

#include <stddef.h>

/**
 * @brief Get the memory that the containers of a working directory have in common
 *
 * All the processes get the same memory, so they must use the same size. It keeps its content until the system
 * restarts, even if nobody is using it.
 *
 * @return The memory, or NULL on failure
 */
void *ocre_shared_heap_map(const char *workdir, size_t size);

#endif /* OCRE_SHARED_HEAP_H */
