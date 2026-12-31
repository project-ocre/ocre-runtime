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
#include "oci/layer.h"
#include "oci/reference.h"

/* These two are not in the list of the build, to call the parsers of a key and of a signature directly */
#include "oci/keys.c"
#include "oci/signature.c"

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

static void read_key_file(const char *text, struct ocre_error *error)
{
	struct ocre_oci_keys keys = {0};

	(void)add_keys(&keys, "key", text, error);
	ocre_oci_keys_free(&keys);
}

/* These have to be compared with keys that are valid. X is 0 in both. */

static const struct ocre_oci_keys *get_keys(void)
{
	static struct ocre_oci_key both[] = {
		{
			.name = "P-384",
			.curve = OCRE_PLATFORM_ECDSA_P384,
			.point = {0x04, [49] = 0xc3, 0x06, 0x61, 0x0f, 0xb0, 0xae, 0x5a, 0x15, 0x9c, 0xf4, 0x5c, 0x06,
				  0x06, 0x9f,	     0x22, 0xa6, 0xc5, 0xeb, 0x36, 0x41, 0xc6, 0x02, 0xd4, 0x2d, 0xea,
				  0x2c, 0x4b,	     0x4f, 0x75, 0x55, 0x07, 0x93, 0x40, 0x6d, 0x80, 0xd2, 0xb9, 0x1a,
				  0xd5, 0x4f,	     0x90, 0x48, 0xbd, 0x48, 0x7a, 0xf1, 0xad, 0xe1},
		},
		{
			.name = "P-521",
			.curve = OCRE_PLATFORM_ECDSA_P521,
			.point = {0x04, [67] = 0x01, 0x2d, 0xf1, 0x36, 0x01, 0x59, 0x4a, 0x88, 0x3e, 0xf2, 0xd9,
				  0x35, 0xe4,	     0x4b, 0xb9, 0x0b, 0xf4, 0xd6, 0x61, 0x9b, 0x74, 0xe5, 0x2a,
				  0xf7, 0x55,	     0x2f, 0x97, 0x76, 0x90, 0x11, 0xc0, 0x71, 0x9e, 0xb4, 0x39,
				  0xcf, 0xab,	     0x2a, 0x88, 0xd4, 0x0f, 0xe5, 0x9a, 0x2b, 0xed, 0x1f, 0x43,
				  0x55, 0x71,	     0x69, 0xa2, 0xd0, 0xa2, 0xcc, 0xd2, 0x80, 0xc6, 0x07, 0xb9,
				  0x2b, 0xbf,	     0x51, 0xff, 0xe0, 0xb0, 0x78},
		},
	};
	static const struct ocre_oci_keys keys = {.keys = both, .count = 2};

	if (ocre_platform_ecdsa_check_key(both[0].curve, both[0].point) != OCRE_PLATFORM_ECDSA_RIGHT ||
	    ocre_platform_ecdsa_check_key(both[1].curve, both[1].point) != OCRE_PLATFORM_ECDSA_RIGHT) {
		abort();
	}

	return &keys;
}

static void read_raw_signature(const char *data, size_t size)
{
	const char *name;

	if (find_signer((const uint8_t *)data, size, (const uint8_t *)"", 0, get_keys(), &name) !=
	    OCRE_OCI_SIGNED_BY_OTHERS) {
		abort();
	}
}

static void read_bundle(const char *text, size_t size)
{
	const uint8_t digest[OCRE_OCI_DIGEST_SIZE] = {0};
	struct ocre_oci_signatures signatures = {0};

	if (!ocre_oci_signatures_add(&signatures, text, size)) {
		(void)ocre_oci_signatures_check(&signatures, digest, get_keys(), NULL);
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

	switch (data[0] % 13) {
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
		case 9:
			read_key_file(text, &error);
			break;
		case 10:
			(void)read_key((const uint8_t *)text, size, &(struct ocre_oci_key){0});
			break;
		case 11:
			read_raw_signature(text, size);
			break;
		default:
			read_layer_data((uint8_t *)text, size, OCRE_OCI_MEDIA_TAR_GZIP, &error);
			break;
	}

	ocre_error_clear(&error);
	free(text);

	return 0;
}
