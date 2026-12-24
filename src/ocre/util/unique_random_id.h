/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stddef.h>

#include <ocre/ocre.h>

/* Size of a random container ID, including the zero at the end */
#define OCRE_RANDOM_ID_SIZE  8

/* How many IDs to try, if they are already in use */
#define OCRE_RANDOM_ID_TRIES 100

/* generates a random container ID, which can be already in use
 * returns 0 on success
 */
int ocre_util_generate_random_id(char id[OCRE_RANDOM_ID_SIZE]);

/* generates a random container ID that is not in use in the context
 * returns 0 on success
 */
int ocre_util_make_unique_random_container_id(const struct ocre_context *context,
					      char container_id[OCRE_RANDOM_ID_SIZE]);
