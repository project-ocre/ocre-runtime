/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_APPS_IMAGE_H
#define OCRE_TEST_APPS_IMAGE_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <fcntl.h>
#include <unistd.h>

#include <unity.h>
#include <ocre/ocre.h>
#include <ocre/platform/sha256.h>

/* The programs in this directory are embedded in the tests, which make images of them, as the script ocre-image does */

#define TAR_BLOCK 512

static inline void remove_image(struct ocre_context *context, const char *name)
{
	struct ocre_error error;
	const int rc = ocre_context_remove_image(context, name, &error);

	/* After a test that failed or was ignored, each assertion ends the cleanup, even if it is fulfilled */

	if (rc) {
		TEST_FAIL_MESSAGE(error.text);
	}
}

/* The header of a file in a tar file. The checksum counts as eight spaces. */
static inline void make_tar_header(uint8_t *header, const char *name, size_t size)
{
	unsigned int sum = 0;

	memset(header, 0, TAR_BLOCK);
	snprintf((char *)header, 100, "%s", name);
	memcpy(header + 100, "0000755", 8);
	memcpy(header + 108, "0000000", 8);
	memcpy(header + 116, "0000000", 8);
	snprintf((char *)header + 124, 12, "%011o", (unsigned int)size);
	memcpy(header + 136, "00000000000", 12);
	memcpy(header + 148, "        ", 8);
	header[156] = '0';
	memcpy(header + 257,
	       "ustar\0"
	       "00",
	       8);

	for (int i = 0; i < TAR_BLOCK; i++) {
		sum += header[i];
	}

	snprintf((char *)header + 148, 8, "%06o", sum);
}

/* Write the file, or add it to a hash */
static inline void put_bytes(int fd, struct ocre_platform_sha256 *hash, const void *data, size_t size)
{
	if (hash) {
		TEST_ASSERT_EQUAL_INT(0, ocre_platform_sha256_update(hash, data, size));
	} else {
		TEST_ASSERT_EQUAL(size, write(fd, data, size));
	}
}

static inline void put_zeros(int fd, struct ocre_platform_sha256 *hash, size_t size)
{
	static const uint8_t zeros[64];

	for (; size; size -= size < sizeof(zeros) ? size : sizeof(zeros)) {
		put_bytes(fd, hash, zeros, size < sizeof(zeros) ? size : sizeof(zeros));
	}
}

/* The only layer, with the program /program.wasm */
static inline void put_layer(int fd, struct ocre_platform_sha256 *hash, const uint8_t *data, size_t size)
{
	uint8_t header[TAR_BLOCK];

	make_tar_header(header, "program.wasm", size);
	put_bytes(fd, hash, header, sizeof(header));
	put_bytes(fd, hash, data, size);
	put_zeros(fd, hash, -size % TAR_BLOCK + 2 * TAR_BLOCK);
}

static inline size_t get_layer_size(size_t size)
{
	return TAR_BLOCK + size + -size % TAR_BLOCK + 2 * TAR_BLOCK;
}

/* The hash of a text, or of the layer if there is none, as 64 digits */
static inline void get_digest(char *digest, const char *text, const uint8_t *data, size_t size)
{
	uint8_t result[OCRE_PLATFORM_SHA256_SIZE];
	struct ocre_platform_sha256 *hash = ocre_platform_sha256_create();

	TEST_ASSERT_NOT_NULL(hash);

	if (text) {
		put_bytes(-1, hash, text, strlen(text));
	} else {
		put_layer(-1, hash, data, size);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_platform_sha256_finish(hash, result));
	ocre_platform_sha256_destroy(hash);

	for (int i = 0; i < OCRE_PLATFORM_SHA256_SIZE; i++) {
		snprintf(digest + 2 * i, 3, "%02x", result[i]);
	}
}

static inline void write_text(int fd, const char *name, const char *text)
{
	uint8_t header[TAR_BLOCK];
	const size_t size = strlen(text);

	make_tar_header(header, name, size);
	put_bytes(fd, NULL, header, sizeof(header));
	put_bytes(fd, NULL, text, size);
	put_zeros(fd, NULL, -size % TAR_BLOCK);
}

static inline void write_image_file(int fd, const uint8_t *data, size_t size)
{
	static char config[320];
	static char manifest[512];
	static char index[256];
	char layer_digest[65];
	char config_digest[65];
	char manifest_digest[65];
	char path[13 + sizeof(layer_digest)];
	uint8_t header[TAR_BLOCK];

	get_digest(layer_digest, NULL, data, size);
	snprintf(config, sizeof(config),
		 "{\"os\":\"wasip1\",\"architecture\":\"wasm\",\"config\":{\"Entrypoint\":[\"/program.wasm\"]},"
		 "\"rootfs\":{\"type\":\"layers\",\"diff_ids\":[\"sha256:%s\"]}}",
		 layer_digest);
	get_digest(config_digest, config, NULL, 0);
	snprintf(manifest, sizeof(manifest),
		 "{\"schemaVersion\":2,\"config\":{\"mediaType\":\"application/vnd.oci.image.config.v1+json\","
		 "\"digest\":\"sha256:%s\",\"size\":%u},\"layers\":[{\"mediaType\":"
		 "\"application/vnd.oci.image.layer.v1.tar\",\"digest\":\"sha256:%s\",\"size\":%u}]}",
		 config_digest, (unsigned int)strlen(config), layer_digest, (unsigned int)get_layer_size(size));
	get_digest(manifest_digest, manifest, NULL, 0);
	snprintf(index, sizeof(index),
		 "{\"schemaVersion\":2,\"manifests\":[{\"mediaType\":\"application/vnd.oci.image.manifest.v1+json\","
		 "\"digest\":\"sha256:%s\",\"size\":%u}]}",
		 manifest_digest, (unsigned int)strlen(manifest));

	write_text(fd, "index.json", index);
	write_text(fd, "oci-layout", "{\"imageLayoutVersion\":\"1.0.0\"}");
	snprintf(path, sizeof(path), "blobs/sha256/%s", manifest_digest);
	write_text(fd, path, manifest);
	snprintf(path, sizeof(path), "blobs/sha256/%s", config_digest);
	write_text(fd, path, config);

	snprintf(path, sizeof(path), "blobs/sha256/%s", layer_digest);
	make_tar_header(header, path, get_layer_size(size));
	put_bytes(fd, NULL, header, sizeof(header));
	put_layer(fd, NULL, data, size);
	put_zeros(fd, NULL, 2 * TAR_BLOCK);
}

/* Make an image of a program and load it. Returns what ocre_context_load_image() does. */
static inline int load_program(struct ocre_context *context, const char *name, const uint8_t *data, size_t size,
			       struct ocre_error *error)
{
	char path[256];

	snprintf(path, sizeof(path), "%s/image.tar", ocre_context_get_working_directory(context));

	/* The functions from stdio.h do not use the filesystem of Zephyr on native_sim */

	int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	write_image_file(fd, data, size);
	TEST_ASSERT_EQUAL_INT(0, lseek(fd, 0, SEEK_SET));

	const int rc = ocre_context_load_image(context, fd, name, NULL, error);

	TEST_ASSERT_EQUAL_INT(0, close(fd));
	TEST_ASSERT_EQUAL_INT(0, unlink(path));

	return rc;
}

static inline void write_image(struct ocre_context *context, const char *name, const uint8_t *data, size_t size)
{
	struct ocre_error error;
	const int rc = load_program(context, name, data, size, &error);

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, error.text);
}

#endif /* OCRE_TEST_APPS_IMAGE_H */
