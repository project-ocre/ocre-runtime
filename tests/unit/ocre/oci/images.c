/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Complete images, as the script ocre-image, buildx, Docker and Podman write them. The script make_images.sh, in the
 * directory data, has made them. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <unity.h>

#include "oci/layer.h"

#include "oci_fixture.h"

static const char *const wasm_only[] = {"wasip1/wasm", NULL};
static const char *const arm_first[] = {"wasip1/arm/v8m", "wasip1/wasm", NULL};

/* The archive, and what was found in it */

static struct layer_test archive;
static struct ocre_oci_files archive_files;
static struct ocre_oci_index index_;
static struct ocre_oci_manifest manifest;
static struct ocre_oci_config config;
static struct ocre_oci_files files;
static struct layer_test layers[2];

void setUp(void)
{
	archive = (struct layer_test){.media = OCRE_OCI_MEDIA_TAR_GZIP};
	memset(layers, 0, sizeof(layers));
}

void tearDown(void)
{
	bytes_free(&archive.tar);
	bytes_free(&layers[0].tar);
	bytes_free(&layers[1].tar);
	ocre_oci_files_free(&archive_files);
	ocre_oci_files_free(&files);
	ocre_oci_index_free(&index_);
	ocre_oci_manifest_free(&manifest);
	ocre_oci_config_free(&config);
}

/* The digest of the archive is not written anywhere, so it is read twice */

static void open_archive(const char *name)
{
	struct bytes gzip = read_data(name);

	ASSERT_FAILS("another digest", read_layer(&archive, &gzip, &archive_files));

	struct bytes tar = archive.tar;

	archive.tar = (struct bytes){0};
	archive.plain = &tar;
	ocre_oci_files_free(&archive_files);
	ASSERT_WORKS(read_layer(&archive, &gzip, &archive_files));
	bytes_free(&tar);
	bytes_free(&gzip);
}

static struct bytes find_file(const char *path)
{
	const struct ocre_oci_file *file = ocre_oci_files_find(&archive_files, path);

	TEST_ASSERT_NOT_NULL_MESSAGE(file, path);
	TEST_ASSERT_EQUAL_INT(OCRE_OCI_FILE, file->type);

	return (struct bytes){.data = archive.tar.data + file->offset, .size = file->size};
}

/* A file of the image, with its digest and its size checked */

static struct bytes find_blob(const struct ocre_oci_descriptor *descriptor)
{
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];
	char path[128];
	int len = snprintf(path, sizeof(path), "blobs/sha256/");

	for (int i = 0; i < OCRE_OCI_DIGEST_SIZE; i++) {
		len += snprintf(path + len, sizeof(path) - len, "%02x", descriptor->digest[i]);
	}

	struct bytes blob = find_file(path);

	make_digest(blob.data, blob.size, digest);
	TEST_ASSERT_EQUAL_MEMORY(descriptor->digest, digest, sizeof(digest));
	TEST_ASSERT_EQUAL_UINT64(descriptor->size, blob.size);

	return blob;
}

static void parse_index(struct bytes text)
{
	struct ocre_error error = {0};

	ocre_oci_index_free(&index_);
	ASSERT_WORKS(check_error(ocre_oci_index_parse((const char *)text.data, text.size, &index_, &error), &error));
}

/* Goes from index.json to the config. Returns negative if the manifest is refused. */

static int read_documents(const char *const *platforms)
{
	struct ocre_error error = {0};
	const struct ocre_oci_index_entry *entry;
	char platform[64] = "";

	parse_index(find_file("index.json"));
	TEST_ASSERT_EQUAL_STRING("ghcr.io/user/hello:1.0", index_.entries[0].name);

	/* An image with several platforms has an index of its own */

	for (;;) {
		entry = ocre_oci_index_select(&index_, platforms, &error);
		TEST_ASSERT_NOT_NULL_MESSAGE(entry, error.text);

		if (entry->platform) {
			snprintf(platform, sizeof(platform), "%s", entry->platform);
		}

		if (entry->descriptor.media != OCRE_OCI_MEDIA_INDEX) {
			break;
		}

		parse_index(find_blob(&entry->descriptor));
	}

	struct bytes text = find_blob(&entry->descriptor);

	if (check_error(ocre_oci_manifest_parse((const char *)text.data, text.size, &manifest, &error), &error)) {
		return -1;
	}

	text = find_blob(&manifest.config);
	ASSERT_WORKS(check_error(ocre_oci_config_parse((const char *)text.data, text.size, &manifest,
						       platform[0] ? platform : NULL, &config, &error),
				 &error));

	return 0;
}

static void read_layers(void)
{
	for (size_t i = 0; i < manifest.layers_count; i++) {
		struct bytes blob = find_blob(&manifest.layers[i]);

		TEST_ASSERT_LESS_THAN_size_t(2, i);
		layers[i].media = manifest.layers[i].media;
		layers[i].diff_id = config.diff_ids[i];
		layers[i].index = (unsigned int)i;
		ASSERT_WORKS(read_layer(&layers[i], &blob, &files));
	}
}

static void check_content(const char *path, const void *content, size_t size)
{
	const struct ocre_oci_file *file = ocre_oci_files_find(&files, path);

	TEST_ASSERT_NOT_NULL_MESSAGE(file, path);
	TEST_ASSERT_EQUAL_UINT64(size, file->size);
	TEST_ASSERT_EQUAL_MEMORY(content, layers[file->layer].tar.data + file->offset, size);
}

static void check_settings(void)
{
	TEST_ASSERT_EQUAL_STRING("hello.wasm", config.program);
	TEST_ASSERT_EQUAL_STRING("/hello.wasm", config.entrypoint[0]);
	TEST_ASSERT_NULL(config.entrypoint[1]);
	TEST_ASSERT_EQUAL_STRING("--port", config.command[0]);
	TEST_ASSERT_EQUAL_STRING("80", config.command[1]);
	TEST_ASSERT_NULL(config.command[2]);
	TEST_ASSERT_EQUAL_size_t(2, config.needs_count);

	/* The order of the labels is not always the same */

	const struct ocre_oci_need *server = &config.needs[strcmp(config.needs[0].name, "server") ? 1 : 0];
	const struct ocre_oci_need *led = &config.needs[server == config.needs ? 1 : 0];

	TEST_ASSERT_EQUAL_STRING("Where to, or address", server->about);
	TEST_ASSERT_FALSE(server->optional);
	TEST_ASSERT_EQUAL_STRING("/dev/led", led->subject);
	TEST_ASSERT_EQUAL_STRING("out", led->words[0]);
	TEST_ASSERT_TRUE(led->optional);

	/* Docker and Podman add PATH before it */

	char **variable = config.environment;

	while (*variable && strcmp(*variable, "MODE=auto")) {
		variable++;
	}

	TEST_ASSERT_NOT_NULL(*variable);
}

static void check_image(const char *name, enum ocre_oci_media media, bool has_web)
{
	open_archive(name);
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, read_documents(wasm_only), error_text);
	TEST_ASSERT_EQUAL_INT(media, manifest.layers[0].media);
	check_settings();
	read_layers();
	check_content(config.program, "\0asm\1\0\0\0", 8);

	if (has_web) {
		TEST_ASSERT_EQUAL_size_t(2, manifest.layers_count);
		check_content("web/index.html", "Hello\n", 6);
		check_content("web/start.html", "Hello\n", 6);
		check_content("web/same.html", "Hello\n", 6);
	}
}

static void test_ocre_image(void)
{
	check_image("ocre-image.tar.gz", OCRE_OCI_MEDIA_TAR, false);
}

static void test_ocre_image_gzip(void)
{
	check_image("ocre-image-gzip.tar.gz", OCRE_OCI_MEDIA_TAR_GZIP, false);
}

static void test_ocre_image_platforms(void)
{
	check_image("ocre-image-platforms.tar.gz", OCRE_OCI_MEDIA_TAR, false);
	TEST_ASSERT_NULL(config.aot);
	tearDown();
	setUp();

	open_archive("ocre-image-platforms.tar.gz");
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, read_documents(arm_first), error_text);
	TEST_ASSERT_EQUAL_STRING("wasip1/arm/v8m", config.platform);
	TEST_ASSERT_EQUAL_STRING("wamr-6", config.aot);
	check_settings();
	read_layers();
	check_content(config.program, "\0aot\6\0\0\0", 8);
}

static void test_ocre_image_artifact(void)
{
	open_archive("ocre-image-artifact.tar.gz");
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, read_documents(wasm_only), error_text);
	TEST_ASSERT_TRUE(manifest.is_artifact);
	TEST_ASSERT_NULL(config.program);

	struct bytes program = find_blob(&manifest.layers[0]);

	layers[0].media = manifest.layers[0].media;
	ASSERT_WORKS(read_layer(&layers[0], &program, NULL));
	TEST_ASSERT_EQUAL_size_t(8, layers[0].tar.size);
	TEST_ASSERT_EQUAL_MEMORY("\0asm\1\0\0\0", layers[0].tar.data, 8);
}

/* With a record about the build, which is one more entry of the index */

static void test_buildx(void)
{
	check_image("buildx.tar.gz", OCRE_OCI_MEDIA_TAR, true);
	TEST_ASSERT_EQUAL_size_t(2, index_.count);
	TEST_ASSERT_FALSE(index_.entries[1].is_image);
}

/* With the types of Docker */

static void test_buildx_gzip(void)
{
	check_image("buildx-gzip.tar.gz", OCRE_OCI_MEDIA_TAR_GZIP, true);
}

static void test_buildx_zstd(void)
{
	open_archive("buildx-zstd.tar.gz");
	TEST_ASSERT_EQUAL_INT(-1, read_documents(wasm_only));
	TEST_ASSERT_EQUAL_STRING("Layer 1 is compressed with zstd. Build the image with 'compression=gzip' or "
				 "'compression=uncompressed'",
				 error_text);
}

static void test_docker(void)
{
	check_image("docker.tar.gz", OCRE_OCI_MEDIA_TAR_GZIP, true);
}

static void test_podman(void)
{
	check_image("podman.tar.gz", OCRE_OCI_MEDIA_TAR, true);
}

static void test_podman_gzip(void)
{
	check_image("podman-gzip.tar.gz", OCRE_OCI_MEDIA_TAR_GZIP, true);
}

int main(void)
{
	UNITY_BEGIN();

	RUN_TEST(test_ocre_image);
	RUN_TEST(test_ocre_image_gzip);
	RUN_TEST(test_ocre_image_platforms);
	RUN_TEST(test_ocre_image_artifact);
	RUN_TEST(test_buildx);
	RUN_TEST(test_buildx_gzip);
	RUN_TEST(test_buildx_zstd);
	RUN_TEST(test_docker);
	RUN_TEST(test_podman);
	RUN_TEST(test_podman_gzip);

	return UNITY_END();
}
