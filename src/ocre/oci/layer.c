/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/error.h>
#include <ocre/platform/config.h>
#include <ocre/platform/sha256.h>

#ifdef CONFIG_OCRE_IMAGE_GZIP
#include <miniz.h>
#endif

#include "layer.h"
#include "tar.h"

#ifdef CONFIG_OCRE_IMAGE_GZIP

enum gzip_state {
	GZIP_HEADER,
	GZIP_EXTRA_SIZE,
	GZIP_EXTRA,
	GZIP_NAME,
	GZIP_COMMENT,
	GZIP_HEADER_CRC,
	GZIP_DATA,
	GZIP_TRAILER,
};

#define GZIP_FLAG_HEADER_CRC 0x02
#define GZIP_FLAG_EXTRA	     0x04
#define GZIP_FLAG_NAME	     0x08
#define GZIP_FLAG_COMMENT    0x10
#define GZIP_FLAGS_UNKNOWN   0xe0

struct gzip {
	enum gzip_state state;
	bool complete; /* There was at least one member. Several can follow each other. */
	uint8_t flags;
	size_t count;	   /* Bytes that were read in this state */
	size_t extra_size; /* Of a part of the header that nobody needs */
	size_t position;   /* In the window */
	tinfl_decompressor inflator;
	uint8_t window[TINFL_LZ_DICT_SIZE];
};

#endif

struct ocre_oci_layer {
	struct ocre_oci_layer_options options;
	enum ocre_oci_media media;
	uint64_t size; /* From the manifest */
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];
	uint8_t diff_id[OCRE_OCI_DIGEST_SIZE];
	uint64_t received;
	uint64_t unpacked;
	bool failed;
	struct ocre_platform_sha256 *hash;     /* Of what arrives */
	struct ocre_platform_sha256 *tar_hash; /* Of the tar file, only for gzip. Otherwise it is the same. */
#ifdef CONFIG_OCRE_IMAGE_GZIP
	struct gzip *gzip; /* Only for gzip */
#endif
	struct ocre_error *error; /* Of the function that is running */
	struct ocre_oci_tar *tar; /* Not for OCRE_OCI_MEDIA_WASM */
};

_Static_assert(OCRE_PLATFORM_SHA256_SIZE == OCRE_OCI_DIGEST_SIZE, "a digest is a SHA-256 hash");

static int no_memory(struct ocre_error *error)
{
	ocre_error_set(error, OCRE_ERROR_FAILED, "There is not enough memory");

	return -1;
}

static void report_invalid(void *context, const char *problem, struct ocre_error *error)
{
	const struct ocre_oci_layer *layer = context;

	ocre_error_set(error, OCRE_ERROR_FAILED, "The image is not valid: layer %u: %s", layer->options.index + 1,
		       problem);
}

static int invalid(struct ocre_oci_layer *layer, const char *problem)
{
	report_invalid(layer, problem, layer->error);

	return -1;
}

static int too_large(void *context, struct ocre_error *error)
{
	const struct ocre_oci_layer *layer = context;

	ocre_error_set(error, OCRE_ERROR_FAILED, "The image is not valid: layer %u is larger than %" PRIu64 " bytes",
		       layer->options.index + 1, layer->options.max_size);

	return -1;
}

static int add_file(void *context, const struct ocre_oci_file *file, struct ocre_error *error)
{
	const struct ocre_oci_layer *layer = context;
	struct ocre_oci_file entry = *file;

	entry.layer = layer->options.index;

	return ocre_oci_files_add(layer->options.files, &entry, error);
}

/* What the tar file has, or the program */

static int put_output(struct ocre_oci_layer *layer, const uint8_t *data, size_t size)
{
	if (size > layer->options.max_size - layer->unpacked) {
		return too_large(layer, layer->error);
	}

	layer->unpacked += size;

	if (layer->tar_hash && ocre_platform_sha256_update(layer->tar_hash, data, size)) {
		return invalid(layer, "its digest cannot be calculated");
	}

	if (layer->options.write && layer->options.write(layer->options.context, data, size) < 0) {
		ocre_error_set(layer->error, OCRE_ERROR_FAILED, "Layer %u of the image cannot be stored: %s",
			       layer->options.index + 1, strerror(errno));
		return -1;
	}

	return layer->tar ? ocre_oci_tar_write(layer->tar, data, size, layer->error) : 0;
}

#ifdef CONFIG_OCRE_IMAGE_GZIP

/* Gzip. The checksum at its end is not checked, because the digest of the tar file is. */

static void start_member(struct gzip *gzip)
{
	gzip->state = GZIP_HEADER;
	gzip->count = 0;
	gzip->position = 0;
	tinfl_init(&gzip->inflator);
}

static bool has_part(const struct gzip *gzip, enum gzip_state part)
{
	switch (part) {
		case GZIP_EXTRA_SIZE:
			return gzip->flags & GZIP_FLAG_EXTRA;
		case GZIP_EXTRA:
			return gzip->flags & GZIP_FLAG_EXTRA && gzip->extra_size;
		case GZIP_NAME:
			return gzip->flags & GZIP_FLAG_NAME;
		case GZIP_COMMENT:
			return gzip->flags & GZIP_FLAG_COMMENT;
		case GZIP_HEADER_CRC:
			return gzip->flags & GZIP_FLAG_HEADER_CRC;
		default:
			return true;
	}
}

/* Goes to the next part of the header that is there. The states have the same order as the parts. */

static void next_part(struct gzip *gzip)
{
	gzip->count = 0;

	do {
		gzip->state++;
	} while (!has_part(gzip, gzip->state));
}

/* Reads one byte that is not compressed data. Returns negative if it is not valid. */

static int read_gzip_byte(struct gzip *gzip, uint8_t byte)
{
	static const uint8_t magic[] = {0x1f, 0x8b, 8};
	const size_t index = gzip->count++;

	switch (gzip->state) {
		case GZIP_HEADER:
			if (index < sizeof(magic) && byte != magic[index]) {
				return -1;
			}

			if (index == sizeof(magic)) {
				gzip->flags = byte;

				if (byte & GZIP_FLAGS_UNKNOWN) {
					return -1;
				}
			}

			if (index == 9) {
				next_part(gzip);
			}

			return 0;
		case GZIP_EXTRA_SIZE:
			if (!index) {
				gzip->extra_size = byte;
				return 0;
			}

			gzip->extra_size |= (size_t)byte << 8;
			next_part(gzip);
			return 0;
		case GZIP_EXTRA:
			if (index + 1 == gzip->extra_size) {
				next_part(gzip);
			}

			return 0;
		case GZIP_NAME:
		case GZIP_COMMENT:
			if (!byte) {
				next_part(gzip);
			}

			return 0;
		case GZIP_HEADER_CRC:
			if (index) {
				next_part(gzip);
			}

			return 0;
		default:
			/* The checksum and the size at the end */

			if (index == 7) {
				gzip->complete = true;
				start_member(gzip);
			}

			return 0;
	}
}

/* Decompresses until the data or this member ends. Returns how many bytes were used, or negative on failure. */

static ptrdiff_t inflate_data(struct ocre_oci_layer *layer, const uint8_t *data, size_t size)
{
	struct gzip *gzip = layer->gzip;
	tinfl_status status;
	size_t used = 0;

	do {
		size_t in_size = size - used;
		size_t out_size = TINFL_LZ_DICT_SIZE - gzip->position;
		const uint8_t *out = gzip->window + gzip->position;

		status = tinfl_decompress(&gzip->inflator, data + used, &in_size, gzip->window,
					  gzip->window + gzip->position, &out_size, TINFL_FLAG_HAS_MORE_INPUT);

		if (status < TINFL_STATUS_DONE) {
			return invalid(layer, "it is not a gzip file, or it is damaged");
		}

		used += in_size;
		gzip->position = (gzip->position + out_size) % TINFL_LZ_DICT_SIZE;

		if (put_output(layer, out, out_size)) {
			return -1;
		}
	} while (status == TINFL_STATUS_HAS_MORE_OUTPUT);

	if (status == TINFL_STATUS_DONE) {
		gzip->state = GZIP_TRAILER;
		gzip->count = 0;
	}

	return (ptrdiff_t)used;
}

static int read_gzip(struct ocre_oci_layer *layer, const uint8_t *data, size_t size)
{
	while (size) {
		ptrdiff_t used = 1;

		if (layer->gzip->state == GZIP_DATA) {
			used = inflate_data(layer, data, size);
			if (used < 0) {
				return -1;
			}
		} else if (read_gzip_byte(layer->gzip, *data)) {
			return invalid(layer, "it is not a gzip file, or it is damaged");
		}

		data += used;
		size -= (size_t)used;
	}

	return 0;
}

static int create_gzip(struct ocre_oci_layer *layer)
{
	layer->tar_hash = ocre_platform_sha256_create();

	/* The window is set to zero, because damaged data can point to what was never written */

	layer->gzip = calloc(1, sizeof(*layer->gzip));

	if (!layer->tar_hash || !layer->gzip) {
		return no_memory(layer->error);
	}

	start_member(layer->gzip);

	return 0;
}

static bool is_gzip_complete(const struct gzip *gzip)
{
	return gzip->complete && gzip->state == GZIP_HEADER && !gzip->count;
}

#else

static int create_gzip(struct ocre_oci_layer *layer)
{
	ocre_error_set(layer->error, OCRE_ERROR_FAILED,
		       "Layer %u is compressed with gzip, and this firmware cannot read it. Build the image with "
		       "'compression=uncompressed'",
		       layer->options.index + 1);

	return -1;
}

#endif

/* Layer */

static struct ocre_oci_tar *create_tar(struct ocre_oci_layer *layer)
{
	const struct ocre_oci_tar_options options = {
		.max_size = layer->options.max_size,
		.entry = add_file,
		.invalid = report_invalid,
		.too_large = too_large,
		.context = layer,
	};

	return ocre_oci_tar_create(&options);
}

struct ocre_oci_layer *ocre_oci_layer_create(const struct ocre_oci_layer_options *options, struct ocre_error *error)
{
	const enum ocre_oci_media media = options->descriptor->media;
	struct ocre_oci_layer *layer = calloc(1, sizeof(*layer));

	if (!layer) {
		no_memory(error);
		return NULL;
	}

	layer->options = *options;
	layer->media = media;
	layer->size = options->descriptor->size;
	memcpy(layer->digest, options->descriptor->digest, sizeof(layer->digest));

	if (options->diff_id) {
		memcpy(layer->diff_id, options->diff_id, sizeof(layer->diff_id));
	}

	layer->error = error;
	layer->hash = ocre_platform_sha256_create();

	if (!layer->hash) {
		no_memory(error);
		ocre_oci_layer_destroy(layer);
		return NULL;
	}

	if (media != OCRE_OCI_MEDIA_WASM && !(layer->tar = create_tar(layer))) {
		no_memory(error);
		ocre_oci_layer_destroy(layer);
		return NULL;
	}

	if (media == OCRE_OCI_MEDIA_TAR_GZIP && create_gzip(layer)) {
		ocre_oci_layer_destroy(layer);
		return NULL;
	}

	return layer;
}

int ocre_oci_layer_write(struct ocre_oci_layer *layer, const void *data, size_t size, struct ocre_error *error)
{
	int rc;

	layer->error = error;

	if (layer->failed) {
		return invalid(layer, "it has already failed");
	}

	if (size > layer->size - layer->received) {
		rc = invalid(layer, "it is larger than the manifest says");
	} else if (ocre_platform_sha256_update(layer->hash, data, size)) {
		rc = invalid(layer, "its digest cannot be calculated");
#ifdef CONFIG_OCRE_IMAGE_GZIP
	} else if (layer->gzip) {
		rc = read_gzip(layer, data, size);
#endif
	} else {
		rc = put_output(layer, data, size);
	}

	layer->received += size;
	layer->failed = rc;

	return rc;
}

static int compare_digest(struct ocre_oci_layer *layer, struct ocre_platform_sha256 *hash, const uint8_t *expected,
			  uint8_t *digest)
{
	if (hash && ocre_platform_sha256_finish(hash, digest)) {
		return invalid(layer, "its digest cannot be calculated");
	}

	if (memcmp(digest, expected, OCRE_OCI_DIGEST_SIZE)) {
		return invalid(layer, "its content has another digest");
	}

	return 0;
}

int ocre_oci_layer_finish(struct ocre_oci_layer *layer, struct ocre_error *error)
{
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];

	layer->error = error;

	if (layer->failed) {
		return invalid(layer, "it has already failed");
	}

	layer->failed = true;

	if (layer->received != layer->size) {
		return invalid(layer, "it is smaller than the manifest says");
	}

	/* First the digest, because it finds everything that was damaged on the way */

	if (compare_digest(layer, layer->hash, layer->digest, digest)) {
		return -1;
	}

	if (layer->media == OCRE_OCI_MEDIA_WASM) {
		return 0;
	}

#ifdef CONFIG_OCRE_IMAGE_GZIP
	if (layer->gzip && !is_gzip_complete(layer->gzip)) {
		return invalid(layer, "the gzip file is not complete");
	}
#endif

	if (ocre_oci_tar_finish(layer->tar, error)) {
		return -1;
	}

	return compare_digest(layer, layer->tar_hash, layer->diff_id, digest);
}

void ocre_oci_layer_destroy(struct ocre_oci_layer *layer)
{
	if (!layer) {
		return;
	}

	ocre_platform_sha256_destroy(layer->hash);
	ocre_platform_sha256_destroy(layer->tar_hash);
#ifdef CONFIG_OCRE_IMAGE_GZIP
	free(layer->gzip);
#endif
	ocre_oci_tar_destroy(layer->tar);
	free(layer);
}

int ocre_oci_program_check(const char *path, const void *head, size_t size, bool compiled, struct ocre_error *error)
{
	static const uint8_t module[] = {0, 'a', 's', 'm', 1, 0, 0, 0};
	static const uint8_t component[] = {0, 'a', 's', 'm', 0x0d, 0, 1, 0};
	static const uint8_t aot[] = {0, 'a', 'o', 't'};
	static const uint8_t elf[] = {0x7f, 'E', 'L', 'F'};
	const char *problem = "is not a WebAssembly file";

	if (size >= sizeof(module) && !memcmp(head, module, sizeof(module))) {
		if (!compiled) {
			return 0;
		}

		problem = "is WebAssembly, but the image says that it is compiled for a processor";
	} else if (size >= sizeof(module) && !memcmp(head, aot, sizeof(aot))) {
		if (compiled) {
			return 0;
		}

		problem = "is compiled for a processor (AOT), but the image says that it is WebAssembly";
	} else if (size >= sizeof(component) && !memcmp(head, component, sizeof(component))) {
		problem = "is a component (wasip2). Ocre runs modules: build it for wasip1";
	} else if (size >= sizeof(elf) && !memcmp(head, elf, sizeof(elf))) {
		problem = "is a program for Linux, not WebAssembly";
	}

	ocre_error_set(error, OCRE_ERROR_FAILED, "'/%.256s' %s", path, problem);

	return -1;
}
