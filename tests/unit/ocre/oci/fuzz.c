/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Random data for all the parsers of the reader, with libFuzzer. The first byte chooses the parser, and the rest is
 * what it reads. Check docs/contributing/tests/UnitTests.md. */

#include <stdlib.h>
#include <string.h>

#include <ocre/error.h>
#include <ocre/platform/sha256.h>

#include "oci/document.h"
#include "oci/keys.h"
#include "oci/layer.h"
#include "oci/reference.h"
#include "oci/signature.h"

static const char *const platforms[] = {"wasip1/arm64", "wasip1/wasm", NULL};

static void read_index(const char *text, size_t size, struct ocre_error *error)
{
	struct ocre_oci_index index;

	if (!ocre_oci_index_parse(text, size, &index, error)) {
		ocre_oci_index_select(&index, platforms, error);
		ocre_oci_index_free(&index);
	}
}

static void read_manifest(const char *text, size_t size, struct ocre_error *error)
{
	struct ocre_oci_manifest manifest;

	if (!ocre_oci_manifest_parse(text, size, &manifest, error)) {
		ocre_oci_manifest_free(&manifest);
	}
}

static void read_config(const char *text, size_t size, bool is_artifact, struct ocre_error *error)
{
	const struct ocre_oci_manifest manifest = {.is_artifact = is_artifact, .layers_count = 1};
	struct ocre_oci_config config;

	if (!ocre_oci_config_parse(text, size, &manifest, NULL, &config, error)) {
		ocre_oci_platform_check(config.platform ? config.platform : "", platforms, error);
		ocre_oci_config_free(&config);
	}
}

/* These two get a text that ends with a zero */

static void read_name(const char *text, bool is_need, struct ocre_error *error)
{
	struct ocre_oci_reference reference;
	struct ocre_oci_need need;

	if (is_need) {
		if (!ocre_oci_need_parse("x", text, &need, error)) {
			ocre_oci_need_free(&need);
		}
	} else if (!ocre_oci_reference_parse(text, &reference, error)) {
		ocre_oci_reference_free(&reference);
	}
}

static int touch_data(void *context, const void *data, size_t size)
{
	unsigned int *sum = context;

	for (size_t i = 0; i < size; i++) {
		*sum += ((const uint8_t *)data)[i];
	}

	return 0;
}

/* The first byte is the size of the pieces. The checksums of a tar file are made right, or almost nothing would get
 * past them. */

static void correct_checksum(uint8_t *header)
{
	unsigned int sum = 0;

	memset(header + 148, ' ', 8);

	for (int i = 0; i < 512; i++) {
		sum += header[i];
	}

	for (int i = 6; i--; sum >>= 3) {
		header[148 + i] = (uint8_t)('0' + (sum & 7));
	}
}

static void read_layer_data(uint8_t *data, size_t size, enum ocre_oci_media media, struct ocre_error *error)
{
	struct ocre_oci_descriptor descriptor = {.media = media, .size = size};
	uint8_t diff_id[OCRE_OCI_DIGEST_SIZE] = {0};
	struct ocre_oci_files files = {0};
	const size_t piece = size ? data[0] + 1 : 1;
	unsigned int sum = 0;

	const struct ocre_oci_layer_options options = {
		.descriptor = &descriptor,
		.diff_id = diff_id,
		.max_size = 1 << 20,
		.files = &files,
		.write = touch_data,
		.context = &sum,
	};

	if (media == OCRE_OCI_MEDIA_TAR) {
		for (size_t i = 0; i + 512 <= size; i += 512) {
			correct_checksum(data + i);
		}
	}

	/* With the right digest, it gets to the checks at the end. For a compressed one, this is not the digest of what
	 * is in it. */

	struct ocre_platform_sha256 *hash = ocre_platform_sha256_create();

	if (hash && !ocre_platform_sha256_update(hash, data, size)) {
		ocre_platform_sha256_finish(hash, descriptor.digest);
		memcpy(diff_id, descriptor.digest, sizeof(diff_id));
	}

	ocre_platform_sha256_destroy(hash);

	struct ocre_oci_layer *layer = ocre_oci_layer_create(&options, error);
	int rc = layer ? 0 : -1;

	for (size_t i = 0; !rc && i < size; i += piece) {
		rc = ocre_oci_layer_write(layer, data + i, piece < size - i ? piece : size - i, error);
	}

	if (!rc) {
		ocre_oci_layer_finish(layer, error);
	}

	ocre_oci_layer_destroy(layer);

	for (size_t i = 0; i < files.count; i++) {
		ocre_oci_files_find(&files, files.files[i].path);
	}

	ocre_oci_files_free(&files);
}

static void read_signature(const char *text, size_t size)
{
	uint8_t subject[OCRE_OCI_DIGEST_SIZE];
	struct ocre_oci_descriptor bundle;

	(void)ocre_oci_signature_parse(text, size, subject, &bundle);
}

/* The bundle has to be compared with a key that is valid. This one is the generator of the curve P-256. */

static void read_bundle(const char *text, size_t size)
{
	static struct ocre_oci_key key = {
		.name = "key",
		.point = {0x6b, 0x17, 0xd1, 0xf2, 0xe1, 0x2c, 0x42, 0x47, 0xf8, 0xbc, 0xe6, 0xe5, 0x63,
			  0xa4, 0x40, 0xf2, 0x77, 0x03, 0x7d, 0x81, 0x2d, 0xeb, 0x33, 0xa0, 0xf4, 0xa1,
			  0x39, 0x45, 0xd8, 0x98, 0xc2, 0x96, 0x4f, 0xe3, 0x42, 0xe2, 0xfe, 0x1a, 0x7f,
			  0x9b, 0x8e, 0xe7, 0xeb, 0x4a, 0x7c, 0x0f, 0x9e, 0x16, 0x2b, 0xce, 0x33, 0x57,
			  0x6b, 0x31, 0x5e, 0xce, 0xcb, 0xb6, 0x40, 0x68, 0x37, 0xbf, 0x51, 0xf5},
	};
	const struct ocre_oci_keys keys = {.keys = &key, .count = 1};
	const uint8_t digest[OCRE_OCI_DIGEST_SIZE] = {0};
	struct ocre_oci_signatures signatures = {0};

	if (!ocre_oci_signatures_add(&signatures, text, size)) {
		(void)ocre_oci_signatures_check(&signatures, digest, &keys, NULL);
	}

	ocre_oci_signatures_free(&signatures);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	struct ocre_error error = {0};

	if (!size) {
		return 0;
	}

	/* A copy, because some of them change it */

	char *text = malloc(size);

	if (!text) {
		return 0;
	}

	memcpy(text, data + 1, size - 1);
	text[size - 1] = '\0';
	size--;

	switch (data[0] % 10) {
		case 0:
			read_index(text, size, &error);
			break;
		case 1:
			read_manifest(text, size, &error);
			break;
		case 2:
			read_config(text, size, false, &error);
			break;
		case 3:
			read_config(text, size, true, &error);
			break;
		case 4:
			read_name(text, true, &error);
			break;
		case 5:
			read_name(text, false, &error);
			break;
		case 6:
			read_layer_data((uint8_t *)text, size, OCRE_OCI_MEDIA_TAR, &error);
			break;
		case 7:
			read_signature(text, size);
			break;
		case 8:
			read_bundle(text, size);
			break;
		default:
			read_layer_data((uint8_t *)text, size, OCRE_OCI_MEDIA_TAR_GZIP, &error);
			break;
	}

	ocre_error_clear(&error);
	free(text);

	return 0;
}
