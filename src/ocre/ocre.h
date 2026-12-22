/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ocre/ocre.h>

/* The settings of a container, in its directory. With them, it can be loaded by another process. */
#define OCRE_CONTAINER_CONFIG_FILE "config"

const struct ocre_runtime_vtable *ocre_get_runtime(const char *name);
