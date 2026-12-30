/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OCI_WANTED_H
#define OCRE_OCI_WANTED_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "document.h"

/**
 * @file
 * @brief The parts of a file that an image needs
 *
 * If index.json is the first part, the others are known before they arrive: the index names the manifests, and a
 * manifest names the config and the layers. So the programs for other processors do not have to be stored.
 */

/** A part that is needed */
struct ocre_oci_wanted_part {
	struct ocre_oci_descriptor descriptor;
	bool has_arrived;
};

/** All of them. Empty it with {0}. */
struct ocre_oci_wanted {
	size_t count;
	struct ocre_oci_wanted_part *parts;
	size_t documents; /**< The ones that name more parts, and have not arrived yet */
};

/** @brief Add a part. One that is there already stays as it is. Returns 0 on success, negative if there is no memory.
 */
int ocre_oci_wanted_add(struct ocre_oci_wanted *wanted, const struct ocre_oci_descriptor *descriptor);

/** @brief Find a part. Returns NULL if it is not needed, or not known yet. The next one that is added can move it. */
struct ocre_oci_wanted_part *ocre_oci_wanted_find(const struct ocre_oci_wanted *wanted, const uint8_t *digest);

/** @brief Remember that a part is there now */
void ocre_oci_wanted_set_arrived(struct ocre_oci_wanted *wanted, struct ocre_oci_wanted_part *part);

/** @brief The size of everything that has not arrived yet, in complete blocks of 4 KB */
uint64_t ocre_oci_wanted_get_size(const struct ocre_oci_wanted *wanted);

/** @brief Free the memory. Then it is empty. */
void ocre_oci_wanted_clear(struct ocre_oci_wanted *wanted);

#endif /* OCRE_OCI_WANTED_H */
