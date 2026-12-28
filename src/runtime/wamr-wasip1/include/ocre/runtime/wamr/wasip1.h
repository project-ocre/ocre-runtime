/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_RUNTIME_WAMR_H
#define OCRE_RUNTIME_WAMR_H

#include <ocre/runtime/vtable.h>

/** The runtime engine that is included in Ocre, "wamr/wasip1". ocre_initialize() registers it. */
extern const struct ocre_runtime_vtable ocre_wamr_vtable;

#endif /* OCRE_RUNTIME_WAMR_H */
