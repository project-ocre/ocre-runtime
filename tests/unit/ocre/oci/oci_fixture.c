/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <stdlib.h>

#include <ocre/platform/sha256.h>

#include <ocre/platform/memory.h>

#include "oci/layer.h"

#include "files.h"
#include "oci_fixture.h"

char error_text[1024];

void bytes_add(struct bytes *bytes, const void *data, size_t size)
{
	if (!size) {
		return;
	}

	bytes->data = ocre_platform_realloc(bytes->data, bytes->size + size);
	TEST_ASSERT_NOT_NULL(bytes->data);

	if (data) {
		memcpy(bytes->data + bytes->size, data, size);
	} else {
		memset(bytes->data + bytes->size, 0, size);
	}

	bytes->size += size;
}

void bytes_add_text(struct bytes *bytes, const char *text)
{
	bytes_add(bytes, text, strlen(text));
}

void bytes_free(struct bytes *bytes)
{
	ocre_platform_free(bytes->data);
	*bytes = (struct bytes){0};
}

struct bytes bytes_take(char *data, size_t size)
{
	struct bytes bytes = {0};

	bytes_add(&bytes, data, size);
	free(data);

	return bytes;
}

struct bytes read_data(const char *name)
{
	char path[128];
	size_t size;

	snprintf(path, sizeof(path), "tests/unit/ocre/oci/data/%s", name);

	char *data = read_repository_file(path, &size);

	return bytes_take(data, size);
}

void tar_checksum(uint8_t *header)
{
	unsigned int sum = 0;
	char text[8];

	memset(header + 148, ' ', 8);

	for (int i = 0; i < 512; i++) {
		sum += header[i];
	}

	snprintf(text, sizeof(text), "%06o", sum & 0777777);
	memcpy(header + 148, text, 7);
}

uint8_t *tar_header(struct bytes *tar, char type, const char *name, uint64_t size, const char *link)
{
	char text[32];

	bytes_add(tar, NULL, 512);

	uint8_t *header = tar->data + tar->size - 512;

	/* A name with 100 characters has no zero at its end */

	memcpy(header, name, strlen(name) < 100 ? strlen(name) : 100);
	snprintf(text, sizeof(text), "%011llo", (unsigned long long)size);
	memcpy(header + 124, text, 12);
	header[156] = (uint8_t)type;
	memcpy(header + 157, link, strlen(link) < 100 ? strlen(link) : 100);
	memcpy(header + 257, "ustar\00000", 8);
	tar_checksum(header);

	return header;
}

void tar_content(struct bytes *tar, const void *data, size_t size)
{
	bytes_add(tar, data, size);
	bytes_add(tar, NULL, (512 - size % 512) % 512);
}

void tar_add(struct bytes *tar, char type, const char *name, const char *text)
{
	tar_header(tar, type, name, strlen(text), "");
	tar_content(tar, text, strlen(text));
}

void tar_add_link(struct bytes *tar, char type, const char *name, const char *link)
{
	tar_header(tar, type, name, 0, link);
}

void tar_add_record(struct bytes *tar, char type, const char *key, const char *value)
{
	const size_t rest = strlen(key) + strlen(value) + 3;
	size_t length = rest + 1;
	char *record = malloc(rest + 32);

	TEST_ASSERT_NOT_NULL(record);

	/* The length counts its own digits too */

	while ((size_t)snprintf(record, rest + 32, "%zu", length) + rest != length) {
		length++;
	}

	snprintf(record, rest + 32, "%zu %s=%s\n", length, key, value);
	tar_add(tar, type, "extension", record);
	free(record);
}

void tar_end(struct bytes *tar)
{
	bytes_add(tar, NULL, 1024);
}

struct bytes make_gzip(const struct bytes *content, uint8_t flags)
{
	const uint8_t header[] = {0x1f, 0x8b, 8, flags, 1, 2, 3, 4, 0, 255};
	struct bytes gzip = {0};
	size_t used = 0;
	uint8_t last;

	bytes_add(&gzip, header, sizeof(header));

	if (flags & 4) {
		bytes_add(&gzip, "\x03\0abc", 5);
	}

	if (flags & 8) {
		bytes_add(&gzip, "name", 5);
	}

	if (flags & 16) {
		bytes_add(&gzip, "", 1);
	}

	if (flags & 2) {
		bytes_add(&gzip, "\0\0", 2);
	}

	/* Blocks that are not compressed. The last one is marked. */

	do {
		const size_t left = content->size - used;
		const unsigned int part = left < 65535 ? (unsigned int)left : 65535;

		last = part == left;

		const uint8_t block[] = {last, part & 0xff, part >> 8, ~part & 0xff, (~part >> 8) & 0xff};

		bytes_add(&gzip, block, sizeof(block));

		if (part) {
			bytes_add(&gzip, content->data + used, part);
			used += part;
		}
	} while (!last);

	/* The checksum and the size are wrong, because nobody looks at them */

	bytes_add(&gzip, "\1\2\3\4\5\6\7\x8", 8);

	return gzip;
}

void make_digest(const void *data, size_t size, uint8_t *digest)
{
	struct ocre_platform_sha256 *hash = ocre_platform_sha256_create();

	TEST_ASSERT_NOT_NULL(hash);
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_sha256_update(hash, data, size));
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_sha256_finish(hash, digest));
	ocre_platform_sha256_destroy(hash);
}

int check_error(int rc, struct ocre_error *error)
{
	snprintf(error_text, sizeof(error_text), "%s", error->text ? error->text : "");
	ocre_error_clear(error);
	TEST_ASSERT_EQUAL_INT_MESSAGE(rc < 0, error_text[0] != '\0', error_text);

	return rc;
}

static int write_tar(void *context, const void *data, size_t size)
{
	bytes_add(context, data, size);

	return 0;
}

/* A copy for each piece, so the sanitizer finds a read after its end */

static int write_pieces(struct ocre_oci_layer *layer, const struct bytes *input, size_t piece, struct ocre_error *error)
{
	int rc = 0;

	for (size_t i = 0; !rc && i < input->size; i += piece) {
		const size_t size = piece < input->size - i ? piece : input->size - i;
		uint8_t *copy = malloc(size);

		TEST_ASSERT_NOT_NULL(copy);
		memcpy(copy, input->data + i, size);
		rc = ocre_oci_layer_write(layer, copy, size, error);
		free(copy);
	}

	return rc;
}

int read_layer(struct layer_test *test, const struct bytes *input, struct ocre_oci_files *files)
{
	struct ocre_oci_descriptor descriptor = {.media = test->media, .size = test->size ? test->size : input->size};
	const struct bytes *plain = test->plain ? test->plain : input;
	uint8_t diff_id[OCRE_OCI_DIGEST_SIZE];
	struct ocre_error error = {0};

	bytes_free(&test->tar);
	make_digest(input->data, input->size, descriptor.digest);
	make_digest(plain->data, plain->size, diff_id);

	if (test->digest) {
		memcpy(descriptor.digest, test->digest, sizeof(descriptor.digest));
	}

	const struct ocre_oci_layer_options options = {
		.descriptor = &descriptor,
		.diff_id = test->diff_id ? test->diff_id : diff_id,
		.max_size = test->max_size ? test->max_size : INT64_MAX,
		.index = test->index,
		.files = files,
		.write = write_tar,
		.context = &test->tar,
	};

	struct ocre_oci_layer *layer = ocre_oci_layer_create(&options, &error);
	int rc = -1;

	if (layer) {
		rc = write_pieces(layer, input, test->piece ? test->piece : input->size, &error);
		rc = rc ? rc : ocre_oci_layer_finish(layer, &error);
	}

	ocre_oci_layer_destroy(layer);

	return check_error(rc, &error);
}

struct bytes read_archive(const char *name)
{
	struct layer_test test = {.media = OCRE_OCI_MEDIA_TAR_GZIP};
	struct ocre_oci_files files = {0};
	struct bytes gzip = read_data(name);

	/* Everything is unpacked before the digest is compared, and nobody knows it here */

	ASSERT_FAILS("another digest", read_layer(&test, &gzip, &files));
	ocre_oci_files_free(&files);
	bytes_free(&gzip);

	return test.tar;
}

void add_part(struct bytes *tar, const void *data, size_t size, char *hex)
{
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];
	char name[100];

	make_digest(data, size, digest);

	for (int i = 0; i < OCRE_OCI_DIGEST_SIZE; i++) {
		sprintf(hex + 2 * i, "%02x", digest[i]);
	}

	snprintf(name, sizeof(name), "blobs/sha256/%s", hex);
	tar_header(tar, '0', name, size, "");
	tar_content(tar, data, size);
}

struct bytes make_layer(const char *name)
{
	struct bytes layer = {0};

	if (!strcmp(name, "hello.wasm")) {
		tar_header(&layer, '0', name, 8, "");
		tar_content(&layer, "\0asm\1\0\0\0", 8);
	} else {
		tar_add(&layer, '0', name, "");
	}

	tar_end(&layer);

	return layer;
}

void add_image_documents(struct bytes *tar, struct bytes *entries, const char *name, const struct bytes *const *layers,
			 const struct bytes *const *gzip, int count)
{
	struct bytes unused = {0};
	char text[1024];
	char diff_ids[400] = "";
	char descriptors[1000] = "";
	char hex[65];
	char config[1024];

	TEST_ASSERT_LESS_OR_EQUAL_INT(4, count);

	for (int i = 0; i < count; i++) {
		const struct bytes *part = gzip ? gzip[i] : layers[i];

		add_part(&unused, layers[i]->data, layers[i]->size, hex);
		sprintf(diff_ids + strlen(diff_ids), "%s\"sha256:%s\"", i ? "," : "", hex);
		add_part(&unused, part->data, part->size, hex);
		sprintf(descriptors + strlen(descriptors),
			"%s{\"mediaType\":\"application/vnd.oci.image.layer.v1.tar%s\",\"digest\":\"sha256:%s\","
			"\"size\":%zu}",
			i ? "," : "", gzip ? "+gzip" : "", hex, part->size);
	}

	bytes_free(&unused);
	snprintf(config, sizeof(config),
		 "{\"os\":\"wasip1\",\"architecture\":\"wasm\",\"config\":{\"Entrypoint\":[\"/hello.wasm\"]},"
		 "\"rootfs\":{\"type\":\"layers\",\"diff_ids\":[%s]}}",
		 diff_ids);
	add_part(tar, config, strlen(config), hex);

	struct bytes manifest = {0};

	snprintf(text, sizeof(text),
		 "{\"schemaVersion\":2,\"config\":{\"mediaType\":\"application/vnd.oci.image.config.v1+json\","
		 "\"digest\":\"sha256:%s\",\"size\":%zu},\"layers\":[",
		 hex, strlen(config));
	bytes_add_text(&manifest, text);
	bytes_add_text(&manifest, descriptors);
	bytes_add_text(&manifest, "]}");
	add_part(tar, manifest.data, manifest.size, hex);
	snprintf(text, sizeof(text),
		 "%s{\"mediaType\":\"application/vnd.oci.image.manifest.v1+json\",\"digest\":\"sha256:%s\","
		 "\"size\":%zu,\"annotations\":{\"io.containerd.image.name\":\"%s\"}}",
		 entries->size ? "," : "", hex, manifest.size, name);
	bytes_add_text(entries, text);
	bytes_free(&manifest);
}

void end_images(struct bytes *tar, struct bytes *entries)
{
	struct bytes index = {0};

	bytes_add_text(&index, "{\"schemaVersion\":2,\"manifests\":[");
	bytes_add(&index, entries->data, entries->size);
	bytes_add_text(&index, "]}");
	tar_header(tar, '0', "index.json", index.size, "");
	tar_content(tar, index.data, index.size);
	tar_end(tar);
	bytes_free(&index);
	bytes_free(entries);
}
