/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdlib.h>
#include <string.h>

#include "wanted.h"

/* Usual for the file systems */
#define BLOCK_SIZE 4096

static bool names_others(const struct ocre_oci_wanted_part *part)
{
	return part->descriptor.media == OCRE_OCI_MEDIA_INDEX || part->descriptor.media == OCRE_OCI_MEDIA_MANIFEST;
}

int ocre_oci_wanted_add(struct ocre_oci_wanted *wanted, const struct ocre_oci_descriptor *descriptor)
{
	if (ocre_oci_wanted_find(wanted, descriptor->digest)) {
		return 0;
	}

	struct ocre_oci_wanted_part *parts = realloc(wanted->parts, (wanted->count + 1) * sizeof(*parts));
	if (!parts) {
		return -1;
	}

	wanted->parts = parts;
	parts[wanted->count] = (struct ocre_oci_wanted_part){.descriptor = *descriptor};
	wanted->documents += names_others(&parts[wanted->count]);
	wanted->count++;

	return 0;
}

struct ocre_oci_wanted_part *ocre_oci_wanted_find(const struct ocre_oci_wanted *wanted, const uint8_t *digest)
{
	for (size_t i = 0; i < wanted->count; i++) {
		if (!memcmp(wanted->parts[i].descriptor.digest, digest, OCRE_OCI_DIGEST_SIZE)) {
			return &wanted->parts[i];
		}
	}

	return NULL;
}

void ocre_oci_wanted_set_arrived(struct ocre_oci_wanted *wanted, struct ocre_oci_wanted_part *part)
{
	if (!part->has_arrived) {
		part->has_arrived = true;
		wanted->documents -= names_others(part);
	}
}

uint64_t ocre_oci_wanted_get_size(const struct ocre_oci_wanted *wanted)
{
	uint64_t blocks = 0;

	for (size_t i = 0; i < wanted->count; i++) {
		const uint64_t size = wanted->parts[i].descriptor.size;

		if (!wanted->parts[i].has_arrived) {
			blocks += size / BLOCK_SIZE + !!(size % BLOCK_SIZE);
		}
	}

	/* Sizes that do not fit are not real */

	return blocks > UINT64_MAX / BLOCK_SIZE ? UINT64_MAX : blocks * BLOCK_SIZE;
}

void ocre_oci_wanted_clear(struct ocre_oci_wanted *wanted)
{
	free(wanted->parts);
	*wanted = (struct ocre_oci_wanted){0};
}
