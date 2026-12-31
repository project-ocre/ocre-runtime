/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_SAMPLE_SCRIPT_RUNTIME_H
#define OCRE_SAMPLE_SCRIPT_RUNTIME_H

#include <ocre/runtime/vtable.h>

/**
 * @brief A runtime engine whose programs are text files with one command per line
 *
 * The commands are "echo TEXT", "sleep SECONDS" and "exit CODE".
 */
extern const struct ocre_runtime_vtable ocre_sample_script_vtable;

#endif /* OCRE_SAMPLE_SCRIPT_RUNTIME_H */
